CC ?= cc
CFLAGS ?= -O2 -g
CFLAGS += -std=c99 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic -Wshadow -MMD -MP
LDFLAGS ?=
LDLIBS ?=

BUILD_DIR := build
PROG_DIR := $(BUILD_DIR)/programs

ASM_SRCS := src/asm.c src/isa.c
VAX_SRCS := src/main.c src/cpu.c src/isa.c src/debugger.c
ASM_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(ASM_SRCS))
VAX_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(VAX_SRCS))
DEPS := $(ASM_OBJS:.o=.d) $(VAX_OBJS:.o=.d) $(BUILD_DIR)/test_runner.d

SHOWCASE := fib mul sort
SHOWCASE_BINS := $(patsubst %,$(PROG_DIR)/%.bin,$(SHOWCASE))

.PHONY: all clean test programs test-build test-unit demo

all: asm vaxcpu8

asm: $(ASM_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(ASM_OBJS) $(LDLIBS)

vaxcpu8: $(VAX_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(VAX_OBJS) $(LDLIBS)

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR) $(PROG_DIR):
	mkdir -p $@

programs: asm | $(PROG_DIR)
	@set -e; for p in $(SHOWCASE); do \
		echo "ASM  programs/$$p.asm"; \
		./asm programs/$$p.asm -o $(PROG_DIR)/$$p.bin \
			--hex $(PROG_DIR)/$$p.hex --lst $(PROG_DIR)/$$p.lst; \
	done

test-build: all programs tests/test_runner

tests/test_runner: tests/test_runner.c src/cpu.h src/isa.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Isrc -c -o $(BUILD_DIR)/test_runner.o tests/test_runner.c
	$(CC) $(CFLAGS) $(LDFLAGS) -Isrc -o $@ $(BUILD_DIR)/test_runner.o \
		$(BUILD_DIR)/cpu.o $(BUILD_DIR)/isa.o $(LDLIBS)

test: test-build
	./tests/test_runner
	./tests/run_tests.sh

demo: programs
	@echo "--- fib ---"; ./vaxcpu8 run $(PROG_DIR)/fib.bin; echo
	@echo "--- mul ---"; ./vaxcpu8 run $(PROG_DIR)/mul.bin; echo
	@echo "--- sort ---"; ./vaxcpu8 run $(PROG_DIR)/sort.bin; echo

clean:
	rm -rf $(BUILD_DIR) asm vaxcpu8 tests/test_runner

-include $(DEPS)
