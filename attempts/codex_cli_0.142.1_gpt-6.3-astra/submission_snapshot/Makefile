CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -Iinclude
SRC := $(wildcard src/*.c)
BUILD := build

.PHONY: all test test-san bench clean

all: $(BUILD)/smoke $(BUILD)/bench

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/smoke: $(SRC) tests/smoke_test.c include/vm_index.h | $(BUILD)
	$(CC) $(CFLAGS) $(SRC) tests/smoke_test.c -o $@

$(BUILD)/bench: $(SRC) bench/bench.c include/vm_index.h | $(BUILD)
	$(CC) $(CFLAGS) -pthread $(SRC) bench/bench.c -o $@

test: $(BUILD)/smoke
	./$(BUILD)/smoke

test-san: | $(BUILD)
	$(CC) -O1 -g -std=c11 -fsanitize=address,undefined -fno-omit-frame-pointer \
		-fno-sanitize-recover=all -Iinclude $(SRC) tests/smoke_test.c \
		-o $(BUILD)/smoke_san
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
		./$(BUILD)/smoke_san

bench: $(BUILD)/bench
	./$(BUILD)/bench lookup
	./$(BUILD)/bench churn

clean:
	rm -rf $(BUILD)
