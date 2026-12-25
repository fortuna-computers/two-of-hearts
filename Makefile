# Builds the emulator (the kernel as a Linux program) and its tests.
# The board's build will be ESP-IDF's own, over the same kernel/.

BUILD  := build/pc
CFLAGS := -std=c17 -Wall -Wextra -Werror -g -Og -fno-omit-frame-pointer -pthread \
          -Ikernel -Iplatform/pc -Itest $(SANITIZE)
LDFLAGS := -pthread -rdynamic $(SANITIZE)

# Only the PC's own code may use Linux.
$(BUILD)/platform/pc/%.o $(BUILD)/test/pc/%.o: CFLAGS += -D_GNU_SOURCE

object = $(patsubst %.c,$(BUILD)/%.o,$(1))

KERNEL   := $(call object,$(wildcard kernel/*.c platform/pc/*.c))
TESTS    := $(patsubst %.c,$(BUILD)/%,$(wildcard test/platform/*.c))
PC_TESTS := $(BUILD)/test/pc/misuse
TEST_OBJECTS := $(filter-out $(BUILD)/kernel/main.o,$(KERNEL)) $(BUILD)/test/pc/end.o

.PHONY: all test test-threads run-thread-tests clean
.SECONDARY:

all: $(BUILD)/emulator

$(BUILD)/emulator: $(KERNEL)
	$(CC) $(LDFLAGS) -o $@ $^

# Each test is a program with its own kernel_main.
$(TESTS) $(PC_TESTS): %: %.o $(TEST_OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

test: all $(TESTS) $(PC_TESTS)
	@BUILD=$(BUILD) test/run.sh $(TESTS) test/pc/crashes.sh

# The same tests under ThreadSanitizer, which finds data that two threads use without a lock.
test-threads:
	@$(MAKE) --no-print-directory BUILD=build/pc-threads SANITIZE=-fsanitize=thread run-thread-tests

run-thread-tests: $(TESTS)
	@test/run.sh $(TESTS)

clean:
	rm -rf build

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
