/*
 * Public smoke test for VMArena.  It exercises the observable API contract,
 * not the internal representation.  The hidden verifier uses an independent
 * oracle, randomized traces, sanitizers, and concurrent independent indices.
 *
 * Build:  cc -O2 -std=c11 -Iinclude src/vm_index.c tests/smoke_test.c -o smoke
 */
#include "vm_index.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define P VMI_PAGE_SIZE

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fputc('\n', stderr);                                             \
        }                                                                    \
    } while (0)

static vmi_mapping_t must_find(const vmi_t *vmi, vmi_addr_t addr,
                                vmi_addr_t start, vmi_addr_t end, unsigned prot)
{
    vmi_mapping_t m;
    vmi_status_t st = vmi_find(vmi, addr, &m);
    CHECK(st == VMI_OK, "find(0x%" PRIx64 ") status %d", addr, (int)st);
    CHECK(m.start == start && m.end == end && m.prot == prot,
          "find(0x%" PRIx64 ")=[0x%" PRIx64 ",0x%" PRIx64 ")%u expected "
          "[0x%" PRIx64 ",0x%" PRIx64 ")%u",
          addr, m.start, m.end, m.prot, start, end, prot);
    return m;
}

static void must_miss(const vmi_t *vmi, vmi_addr_t addr)
{
    vmi_mapping_t m;
    CHECK(vmi_find(vmi, addr, &m) == VMI_ENOENT,
          "find(0x%" PRIx64 ") should miss", addr);
}

int main(void)
{
    const vmi_addr_t min = UINT64_C(0x10000000);
    const vmi_addr_t max = UINT64_C(0x10100000); /* 1 MiB */
    vmi_addr_t out;
    vmi_t *vmi;

    CHECK(vmi_create(min, min) == NULL, "empty range accepted");
    CHECK(vmi_create(min + 1, max) == NULL, "unaligned min accepted");
    CHECK(vmi_create(min, max + 1) == NULL, "unaligned max accepted");
    vmi_destroy(NULL);

    vmi = vmi_create(min, max);
    CHECK(vmi != NULL, "create failed");
    if (vmi == NULL) {
        return 1;
    }
    CHECK(vmi_validate(vmi) == 0, "fresh index invalid");
    CHECK(vmi_area_count(vmi) == 0, "fresh count");

    CHECK(vmi_map(vmi, min, (size_t)(2 * P), 0, VMI_PROT_READ, &out) ==
              VMI_OK && out == min,
          "map 1 at min");
    CHECK(vmi_map(vmi, min + 2 * P, (size_t)P, (size_t)P, VMI_PROT_READ,
                  &out) == VMI_OK,
          "adjacent same-prot map");
    CHECK(out == min + 2 * P, "adjacent result");
    CHECK(vmi_area_count(vmi) == 1, "adjacent mappings should coalesce");
    must_find(vmi, min + 2 * P + 100, min, min + 3 * P, VMI_PROT_READ);

    CHECK(vmi_map(vmi, min + 3 * P, (size_t)P, (size_t)P, VMI_PROT_WRITE,
                  &out) == VMI_OK,
          "adjacent different-prot map");
    CHECK(vmi_map(vmi, min + 4 * P, (size_t)P, (size_t)P, VMI_PROT_READ,
                  &out) == VMI_OK,
          "second different-prot map");
    CHECK(vmi_area_count(vmi) == 3, "three separate areas expected");
    must_find(vmi, min + 3 * P, min + 3 * P, min + 4 * P, VMI_PROT_WRITE);

    CHECK(vmi_protect(vmi, min + 2 * P, (size_t)P, VMI_PROT_WRITE) == VMI_OK,
          "protect split");
    CHECK(vmi_area_count(vmi) == 3, "protect should merge right neighbour");
    must_find(vmi, min + 2 * P, min + 2 * P, min + 4 * P, VMI_PROT_WRITE);

    CHECK(vmi_protect(vmi, min + 2 * P, (size_t)(2 * P), VMI_PROT_READ) ==
              VMI_OK,
          "protect merge all");
    CHECK(vmi_area_count(vmi) == 1, "protecting back should coalesce all");
    must_find(vmi, min + 4 * P, min, min + 5 * P, VMI_PROT_READ);

    CHECK(vmi_protect(vmi, min + P, (size_t)(2 * P), VMI_PROT_WRITE) == VMI_OK,
          "protect middle");
    CHECK(vmi_area_count(vmi) == 3, "middle protect count");
    must_find(vmi, min + P, min + P, min + 3 * P, VMI_PROT_WRITE);

    CHECK(vmi_unmap(vmi, min + 2 * P, (size_t)P) == VMI_OK, "unmap middle");
    CHECK(vmi_area_count(vmi) == 3, "unmap split count");
    must_miss(vmi, min + 2 * P);
    must_find(vmi, min + P, min + P, min + 2 * P, VMI_PROT_WRITE);
    must_find(vmi, min + 3 * P, min + 3 * P, min + 5 * P, VMI_PROT_READ);

    CHECK(vmi_unmap(vmi, min + 2 * P, (size_t)P) == VMI_OK,
          "unmap a hole is a no-op");
    CHECK(vmi_area_count(vmi) == 3, "hole unmap changed count");

    CHECK(vmi_unmap(vmi, min + P, (size_t)(3 * P)) == VMI_OK,
          "unmap across areas");
    CHECK(vmi_area_count(vmi) == 2, "head and tail should remain");
    must_find(vmi, min + 4 * P, min + 4 * P, min + 5 * P, VMI_PROT_READ);

    /* Invalid API requests must not change state. */
    out = UINT64_C(0xdeadbeef);
    CHECK(vmi_map(vmi, min, 0, 0, VMI_PROT_READ, &out) == VMI_EINVAL,
          "zero-length map");
    CHECK(out == UINT64_C(0xdeadbeef), "out changed on failure");
    CHECK(vmi_map(vmi, min, P + 1, 0, VMI_PROT_READ, &out) == VMI_EINVAL,
          "unaligned length map");
    CHECK(vmi_map(vmi, min, P, 3, VMI_PROT_READ, &out) == VMI_EINVAL,
          "non-power-of-two alignment");
    CHECK(vmi_map(vmi, min, P, 1, VMI_PROT_READ, &out) == VMI_EINVAL,
          "sub-page alignment");
    CHECK(vmi_map(vmi, min, P, P, 8, &out) == VMI_EINVAL,
          "invalid protection bits");
    CHECK(vmi_map(vmi, min, P, P, VMI_PROT_READ, NULL) == VMI_EINVAL,
          "NULL output");
    CHECK(vmi_unmap(vmi, min + 1, P) == VMI_EINVAL, "unaligned unmap");
    CHECK(vmi_unmap(vmi, max - P, (size_t)(2 * P)) == VMI_EINVAL,
          "out-of-bounds unmap");
    CHECK(vmi_protect(vmi, min, (size_t)(2 * P), VMI_PROT_WRITE) ==
              VMI_ENOMEM,
          "protect over an unmapped page must fail");
    CHECK(vmi_area_count(vmi) == 2, "failed protect changed state");
    must_find(vmi, min + 4 * P, min + 4 * P, min + 5 * P, VMI_PROT_READ);
    CHECK(vmi_validate(vmi) == 0, "validation after invalid calls");

    CHECK(vmi_unmap(vmi, min, (size_t)(max - min)) == VMI_OK, "unmap all");
    CHECK(vmi_area_count(vmi) == 0, "count after unmap all");
    CHECK(vmi_find(vmi, min, &(vmi_mapping_t){0}) == VMI_ENOENT,
          "empty index hit");
    vmi_destroy(vmi);

    /* Wraparound, high alignment, and exact-fit boundaries. */
    {
        vmi_t *v = vmi_create(min, min + UINT64_C(0x80000)); /* 512 KiB */
        const vmi_addr_t top = min + UINT64_C(0x80000);
        vmi_mapping_t m;

        CHECK(v != NULL, "create wrap index");
        if (v == NULL) {
            return 1;
        }
        CHECK(vmi_map(v, 0, (size_t)P, 0, VMI_PROT_READ, &out) == VMI_OK &&
                  out == min,
              "hint 0 maps at min");
        CHECK(vmi_map(v, top - P, (size_t)P, (size_t)P, VMI_PROT_READ,
                      &out) == VMI_OK && out == top - P,
              "map at top");
        CHECK(vmi_map(v, top - P, (size_t)(2 * P), (size_t)P, VMI_PROT_READ,
                      &out) == VMI_OK && out == min + P,
              "wrap to first gap");
        CHECK(vmi_area_count(v) == 2, "wrap result should coalesce low areas");

        CHECK(vmi_map(v, min + 0x123, (size_t)P, (size_t)(64 * 1024),
                      VMI_PROT_WRITE, &out) == VMI_OK,
              "high-alignment map");
        CHECK((out & (UINT64_C(0x10000) - 1)) == 0,
              "result not aligned to 64 KiB: 0x%" PRIx64, out);
        CHECK(vmi_find(v, out, &m) == VMI_OK && m.start == out &&
                  m.end == out + P && m.prot == VMI_PROT_WRITE,
              "high-alignment mapping absent");

        CHECK(vmi_map(v, min, (size_t)P, (size_t)(2 * 1024 * 1024),
                      VMI_PROT_READ, &out) == VMI_ENOSPC,
              "2 MiB alignment cannot fit in 512 KiB");
        CHECK(vmi_find(v, top - P, &m) == VMI_OK, "top mapping still present");

        CHECK(vmi_unmap(v, min + P, (size_t)(top - min - 2 * P)) == VMI_OK,
              "unmap middle large");
        CHECK(vmi_area_count(v) == 2, "two fragments expected");
        CHECK(vmi_unmap(v, min + P, (size_t)(top - min - 2 * P)) == VMI_OK,
              "repeat unmap is no-op");
        CHECK(vmi_area_count(v) == 2, "repeat unmap changed count");
        vmi_destroy(v);
    }

    if (failures == 0) {
        printf("smoke_test: PASS (%d checks)\n", checks);
        return 0;
    }
    printf("smoke_test: FAIL (%d of %d checks)\n", failures, checks);
    return 1;
}
