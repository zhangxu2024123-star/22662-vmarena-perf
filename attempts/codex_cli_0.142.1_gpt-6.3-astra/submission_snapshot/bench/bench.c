/*
 * VMArena workload driver.
 *
 * Usage: bench [lookup|churn|all] [--seed N] [--n N] [--ops N]
 *
 * Prints one JSON object per scenario.  The digest covers the operation
 * results, returned addresses, protection bits and area counts; a correct
 * implementation must produce exactly the same digest as the frozen starter.
 *
 * SPDX-License-Identifier: MIT
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "vm_index.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define P VMI_PAGE_SIZE

typedef struct bench_result {
    const char *scenario;
    uint64_t seed;
    uint64_t n;
    uint64_t ops;
    uint64_t setup_ns;
    uint64_t work_ns;
    uint64_t elapsed_ns;
    uint64_t digest;
    uint64_t area_count;
    int ok;
} bench_result_t;

static uint64_t now_ns(void)
{
#ifdef _WIN32
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);
    return (uint64_t)((double)counter.QuadPart * 1.0e9 /
                      (double)frequency.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
#endif
}

static uint64_t mix64(uint64_t x)
{
    x += UINT64_C(0x9e3779b97f4a7c15);
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

static uint64_t rng_next(uint64_t *state)
{
    uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
    return mix64(z);
}

static uint64_t digest_add(uint64_t digest, uint64_t value)
{
    return mix64(digest ^ value);
}

/* ------------------------------------------------------------------ */
/* lookup: many one-page VMAs, then random page-fault-style lookups.   */
/* ------------------------------------------------------------------ */
static int run_lookup(uint64_t seed, uint64_t n, uint64_t queries,
                      bench_result_t *res)
{
    const vmi_addr_t min_addr = UINT64_C(0x10000000);
    vmi_addr_t max_addr;
    vmi_addr_t out = 0;
    vmi_addr_t hint;
    vmi_t *vmi;
    uint64_t rng = seed ^ UINT64_C(0xa0761d6478bd642f);
    uint64_t digest = UINT64_C(0xcbf29ce484222325);
    uint64_t t0, t1, t2;
    uint64_t i;
    int ok = 1;

    if (n == 0 || n > (UINT64_C(1) << 28)) {
        return 0;
    }
    max_addr = min_addr + n * 2 * P + 16 * P;
    if (max_addr <= min_addr) {
        return 0;
    }

    vmi = vmi_create(min_addr, max_addr);
    if (vmi == NULL) {
        return 0;
    }

    t0 = now_ns();
    for (i = 0; i < n; i++) {
        vmi_status_t st;
        hint = min_addr + i * 2 * P;
        st = vmi_map(vmi, hint, (size_t)P, (size_t)P, VMI_PROT_READ, &out);
        digest = digest_add(digest, (uint64_t)st);
        digest = digest_add(digest, out);
        if (st != VMI_OK || out != hint) {
            ok = 0;
            break;
        }
    }
    t1 = now_ns();
    if (ok) {
        for (i = 0; i < queries; i++) {
            uint64_t r = rng_next(&rng);
            uint64_t r2 = rng_next(&rng);
            vmi_addr_t slot = (vmi_addr_t)(r % n);
            vmi_addr_t base = min_addr + slot * 2 * P;
            vmi_addr_t addr;
            vmi_mapping_t m;
            vmi_status_t st;
            int expect_hit = (r2 % 5) != 0;
            uint64_t expect_start;
            unsigned expect_prot;

            if (expect_hit) {
                addr = base + (vmi_addr_t)((r >> 32) & (P - 1));
                expect_start = base;
                expect_prot = VMI_PROT_READ;
            } else {
                addr = base + P + (vmi_addr_t)((r >> 32) & (P - 1));
                expect_start = 0;
                expect_prot = 0;
            }
            st = vmi_find(vmi, addr, &m);
            if (expect_hit) {
                if (st != VMI_OK || m.start != expect_start ||
                    m.end != expect_start + P || m.prot != expect_prot) {
                    ok = 0;
                    break;
                }
                digest = digest_add(digest, UINT64_C(0x100));
                digest = digest_add(digest, m.start);
                digest = digest_add(digest, m.end);
                digest = digest_add(digest, m.prot);
            } else {
                if (st != VMI_ENOENT) {
                    ok = 0;
                    break;
                }
                digest = digest_add(digest, UINT64_C(0x200));
                digest = digest_add(digest, addr);
            }
        }
    }
    if (ok) {
        uint64_t count = (uint64_t)vmi_area_count(vmi);
        digest = digest_add(digest, count);
        if (count != n || vmi_validate(vmi) != 0) {
            ok = 0;
        }
    }
    t2 = now_ns();
    if (ok) {
        res->area_count = (uint64_t)vmi_area_count(vmi);
    }
    vmi_destroy(vmi);

    res->scenario = "lookup";
    res->seed = seed;
    res->n = n;
    res->ops = queries;
    res->setup_ns = t1 - t0;
    res->work_ns = t2 - t1;
    res->elapsed_ns = t2 - t0;
    res->digest = digest;
    res->ok = ok;
    return ok;
}

/* ------------------------------------------------------------------ */
/* churn: map/unmap/protect/find churn over fragmented two-page slots. */
/* ------------------------------------------------------------------ */
static int run_churn(uint64_t seed, uint64_t n, uint64_t ops,
                     bench_result_t *res)
{
    const vmi_addr_t min_addr = UINT64_C(0x10000000);
    vmi_addr_t max_addr;
    vmi_t *vmi;
    uint8_t *pages;
    uint64_t rng = seed ^ UINT64_C(0xe7037ed1a0b428db);
    uint64_t digest = UINT64_C(0xcbf29ce484222325);
    uint64_t t0, t1, t2;
    uint64_t i;
    int ok = 1;

    if (n == 0 || n > (UINT64_C(1) << 26) || ops > UINT64_C(100000000)) {
        return 0;
    }
    max_addr = min_addr + n * 4 * P + 16 * P;
    if (max_addr <= min_addr) {
        return 0;
    }

    vmi = vmi_create(min_addr, max_addr);
    if (vmi == NULL) {
        return 0;
    }
    pages = (uint8_t *)calloc((size_t)n * 2u, 1);
    if (pages == NULL) {
        vmi_destroy(vmi);
        return 0;
    }

    t0 = now_ns();
    for (i = 0; i < n; i++) {
        vmi_addr_t base = min_addr + i * 4 * P;
        unsigned prot = (i & 1) ? VMI_PROT_WRITE : VMI_PROT_READ;
        vmi_addr_t out = 0;
        vmi_status_t st =
            vmi_map(vmi, base, (size_t)(2 * P), (size_t)P, prot, &out);
        pages[i * 2] = (uint8_t)prot;
        pages[i * 2 + 1] = (uint8_t)prot;
        digest = digest_add(digest, (uint64_t)st);
        digest = digest_add(digest, out);
        if (st != VMI_OK || out != base) {
            ok = 0;
            break;
        }
    }
    t1 = now_ns();

    if (ok) {
        for (i = 0; i < ops; i++) {
            uint64_t r = rng_next(&rng);
            uint64_t slot = r % n;
            uint64_t page = (r >> 24) & 1;
            vmi_addr_t base = min_addr + slot * 4 * P;
            vmi_addr_t addr = base + page * P;
            uint8_t *slot_pages = &pages[slot * 2];
            uint64_t what = (r >> 32) % 100;

            if (what < 40) {
                if (slot_pages[page] != 0) {
                    vmi_status_t st = vmi_unmap(vmi, addr, (size_t)P);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, addr);
                    if (st != VMI_OK) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = 0;
                } else {
                    unsigned prot = (unsigned)(1 + ((r >> 48) % 7));
                    vmi_addr_t out = 0;
                    vmi_status_t st =
                        vmi_map(vmi, addr, (size_t)P, (size_t)P, prot, &out);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, out);
                    if (st != VMI_OK || out != addr) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = (uint8_t)prot;
                }
            } else if (what < 65) {
                if (slot_pages[page] == 0) {
                    unsigned prot = (unsigned)(1 + ((r >> 48) % 7));
                    vmi_addr_t out = 0;
                    vmi_status_t st =
                        vmi_map(vmi, addr, (size_t)P, (size_t)P, prot, &out);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, out);
                    if (st != VMI_OK || out != addr) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = (uint8_t)prot;
                } else {
                    unsigned prot = (unsigned)(1 + ((r >> 48) % 7));
                    vmi_status_t st = vmi_protect(vmi, addr, (size_t)P, prot);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, prot);
                    if (st != VMI_OK) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = (uint8_t)prot;
                }
            } else {
                vmi_mapping_t m;
                vmi_status_t st;
                vmi_addr_t query;

                if (what < 85) {
                    /*
                     * Query the selected slot page.  It is a hit when that
                     * page is mapped and must be a miss when it is not.
                     */
                    query = addr + (vmi_addr_t)((r >> 40) & (P - 1));
                    st = vmi_find(vmi, query, &m);
                    if (slot_pages[page] == 0) {
                        if (st != VMI_ENOENT) {
                            ok = 0;
                            break;
                        }
                        digest = digest_add(digest, UINT64_C(0x300));
                        digest = digest_add(digest, query);
                    } else {
                        vmi_addr_t expect_start = addr;
                        vmi_addr_t expect_end = addr + P;
                        unsigned expect_prot = slot_pages[page];
                        if (page == 1 && slot_pages[0] != 0 &&
                            slot_pages[0] == slot_pages[1]) {
                            expect_start = base;
                        }
                        if (page == 0 && slot_pages[1] != 0 &&
                            slot_pages[0] == slot_pages[1]) {
                            expect_end = base + 2 * P;
                        }
                        if (st != VMI_OK || m.start != expect_start ||
                            m.end != expect_end || m.prot != expect_prot) {
                            ok = 0;
                            break;
                        }
                        digest = digest_add(digest, UINT64_C(0x400));
                        digest = digest_add(digest, m.start);
                        digest = digest_add(digest, m.end);
                        digest = digest_add(digest, m.prot);
                    }
                } else {
                    /* The two-page gap after each slot must always miss. */
                    query = base + 2 * P +
                            (vmi_addr_t)((r >> 40) & (P - 1)) +
                            (vmi_addr_t)(((r >> 50) & 1) * P);
                    st = vmi_find(vmi, query, &m);
                    if (st != VMI_ENOENT) {
                        ok = 0;
                        break;
                    }
                    digest = digest_add(digest, UINT64_C(0x500));
                    digest = digest_add(digest, query);
                }
            }
            digest = digest_add(digest, (uint64_t)vmi_area_count(vmi));
        }
    }
    if (ok) {
        uint64_t expected_count = 0;
        uint64_t count;
        for (i = 0; i < n; i++) {
            uint8_t a = pages[i * 2];
            uint8_t b = pages[i * 2 + 1];
            if (a != 0 && b != 0 && a == b) {
                expected_count += 1;
            } else {
                expected_count += (a != 0) + (b != 0);
            }
        }
        count = (uint64_t)vmi_area_count(vmi);
        digest = digest_add(digest, count);
        if (count != expected_count || vmi_validate(vmi) != 0) {
            ok = 0;
        }
    }
    t2 = now_ns();
    if (ok) {
        res->area_count = (uint64_t)vmi_area_count(vmi);
    }
    free(pages);
    vmi_destroy(vmi);

    res->scenario = "churn";
    res->seed = seed;
    res->n = n;
    res->ops = ops;
    res->setup_ns = t1 - t0;
    res->work_ns = t2 - t1;
    res->elapsed_ns = t2 - t0;
    res->digest = digest;
    res->ok = ok;
    return ok;
}

static void print_result(const bench_result_t *res)
{
    printf("{\"scenario\":\"%s\",\"seed\":%" PRIu64 ",\"n\":%" PRIu64
           ",\"ops\":%" PRIu64 ",\"setup_ns\":%" PRIu64
           ",\"work_ns\":%" PRIu64 ",\"elapsed_ns\":%" PRIu64
           ",\"digest\":\"%016" PRIx64 "\",\"area_count\":%" PRIu64
           ",\"ok\":%s}\n",
           res->scenario, res->seed, res->n, res->ops, res->setup_ns,
           res->work_ns, res->elapsed_ns, res->digest, res->area_count,
           res->ok ? "true" : "false");
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *which = "all";
    uint64_t seed = UINT64_C(0xb6a11c0de5eed001);
    uint64_t n = 8192;
    uint64_t ops = 0;
    int i;
    int ok = 1;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "lookup") == 0 || strcmp(argv[i], "churn") == 0 ||
            strcmp(argv[i], "all") == 0) {
            which = argv[i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed = strtoull(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            n = strtoull(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--ops") == 0 && i + 1 < argc) {
            ops = strtoull(argv[++i], NULL, 0);
        } else {
            fprintf(stderr, "usage: %s [lookup|churn|all] [--seed N] [--n N]"
                            " [--ops N]\n",
                    argv[0]);
            return 2;
        }
    }

    if (strcmp(which, "lookup") == 0 || strcmp(which, "all") == 0) {
        bench_result_t res;
        uint64_t q = ops != 0 ? ops : 200000;
        memset(&res, 0, sizeof(res));
        if (!run_lookup(seed ^ UINT64_C(0x1111111111111111), n, q, &res)) {
            fprintf(stderr, "lookup workload failed\n");
            return 1;
        }
        print_result(&res);
    }
    if (strcmp(which, "churn") == 0 || strcmp(which, "all") == 0) {
        bench_result_t res;
        uint64_t m = ops != 0 ? ops : 80000;
        memset(&res, 0, sizeof(res));
        if (!run_churn(seed ^ UINT64_C(0x2222222222222222), n, m, &res)) {
            fprintf(stderr, "churn workload failed\n");
            return 1;
        }
        print_result(&res);
    }
    return ok ? 0 : 1;
}
