# Builds the emulator (the kernel as a Linux program) and its tests.
# The board's build will be ESP-IDF's own, over the same kernel/.

BUILD  := build/pc
CFLAGS := -std=c17 -Wall -Wextra -Werror -g -Og -fno-omit-frame-pointer -pthread \
          -Ikernel -Iplatform/pc -Itest -I$(BUILD) $(SANITIZE)
LDFLAGS := -pthread -rdynamic $(SANITIZE)

# Only the PC's own code may use Linux.
$(BUILD)/platform/pc/%.o $(BUILD)/test/pc/%.o: CFLAGS += -D_GNU_SOURCE

object = $(patsubst %.c,$(BUILD)/%.o,$(1))

KERNEL   := $(call object,$(wildcard kernel/*.c platform/pc/*.c))
TESTS    := $(patsubst %.c,$(BUILD)/%,$(wildcard test/platform/*.c) \
              $(filter-out test/kernel/log.c,$(wildcard test/kernel/*.c)) \
              test/pc/screen.c)
# Run by the scripts in test/pc, each with its own checks.
SCRIPTED := $(patsubst %.c,$(BUILD)/%,test/kernel/log.c test/pc/misuse.c \
              test/pc/crash.c test/pc/restart.c test/pc/picture.c)
SCRIPTS  := test/pc/log.sh test/pc/emulator.sh test/pc/screenshot.sh
TEST_OBJECTS := $(filter-out $(BUILD)/kernel/main.o,$(KERNEL)) $(BUILD)/test/pc/end.o

# Changes only when the version does, so that main.c isn't compiled every time.
VERSION := $(shell git describe --always --dirty 2>/dev/null || echo unknown)

.PHONY: all run screenshot test test-threads run-thread-tests clean FORCE
.SECONDARY:

all: $(BUILD)/emulator

$(BUILD)/emulator: $(KERNEL)
	$(CC) $(LDFLAGS) -o $@ $^

$(BUILD)/kernel/main.o: $(BUILD)/version.h

$(BUILD)/version.h: FORCE
	@mkdir -p $(@D)
	@echo '#define VERSION "$(VERSION)"' | cmp -s - $@ || echo '#define VERSION "$(VERSION)"' > $@

# make run DIR=<path> uses another folder than ~/.two-of-hearts.
run: all
	@$(BUILD)/emulator $(if $(DIR),--dir '$(DIR)')

# make screenshot, with the same DIR, saves what a running emulator shows.
screenshot:
	@scripts/screenshot.sh $(if $(DIR),'$(DIR)')

# Each test is a program with its own kernel_main.
$(TESTS) $(SCRIPTED): %: %.o $(TEST_OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

test: all $(TESTS) $(SCRIPTED)
	@BUILD=$(BUILD) test/run.sh $(TESTS) $(SCRIPTS) test/pc/crashes.sh

# The same under ThreadSanitizer, which finds data that two threads use without a lock.
# Without the crashes, which it would report as its own.
test-threads:
	@$(MAKE) --no-print-directory BUILD=build/pc-threads SANITIZE=-fsanitize=thread run-thread-tests

run-thread-tests: all $(TESTS) $(SCRIPTED)
	@BUILD=$(BUILD) test/run.sh $(TESTS) $(SCRIPTS)

clean:
	rm -rf build

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
