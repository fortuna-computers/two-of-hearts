# Builds the emulator (the kernel as a Linux program) and its tests. The nano targets, at the
# end, build the same kernel for the board, with ESP-IDF.

SHELL  := /bin/bash
# What a plain `make` builds, whatever rule comes first below.
.DEFAULT_GOAL := all

# On all the cores, unless the command line says how many (make -j1).
ifeq ($(filter -j% --jobserver%,$(MAKEFLAGS)),)
MAKEFLAGS += -j$(shell nproc)
endif

BUILD  := build/pc
comma  := ,
NANO   := build/nano
# LIMITS is a folder with another platform_limits.h, found before platform/pc's.
CFLAGS := -std=c17 -Wall -Wextra -Werror -g -Og -fno-omit-frame-pointer -pthread \
          $(LIMITS:%=-I%) -Ikernel -Ikshell -Iplatform/pc -Ithird_party/fatfs -Ithird_party/monocypher -Itest -I$(BUILD) $(SANITIZE)
LDFLAGS := -pthread -rdynamic $(SANITIZE)

# Only the PC's own code may use Linux.
$(BUILD)/platform/pc/%.o $(BUILD)/test/pc/%.o $(BUILD)/test/small/%.o: CFLAGS += -D_GNU_SOURCE

$(BUILD)/platform/pc/code.o $(BUILD)/platform/pc/sound.o $(BUILD)/test/pc/sound.o \
$(BUILD)/platform/pc/graphics.o $(BUILD)/test/pc/text-grid.o $(BUILD)/test/pc/kshell-crash.o \
$(BUILD)/test/pc/edid.o: \
    CFLAGS += -Iplatform/shared

# Others' code, which isn't written for our warnings.
$(BUILD)/third_party/%.o: CFLAGS += -w

# The window and the speakers need SDL3. Without it (or with make SDL3=, in another BUILD) all
# the rest works.
SDL3 := $(shell pkg-config --exists sdl3 2>/dev/null && echo sdl3)
ifneq ($(SDL3),)
SDL3_CFLAGS := $(shell pkg-config --cflags $(SDL3))
SDL3_LIBS   := $(shell pkg-config --libs $(SDL3))
endif
NOT_BUILT := $(if $(SDL3),platform/pc/window-none.c platform/pc/speaker-none.c,\
               platform/pc/window.c platform/pc/speaker.c)
$(addprefix $(BUILD)/,platform/pc/window.o platform/pc/speaker.o test/pc/window.o): \
    CFLAGS += $(SDL3_CFLAGS)

# The test programs, which the emulator loads. Never with SANITIZE: two copies of a program at the
# same address, one after the other, would be reported as threads without a lock.
PROGRAM_CFLAGS  := -std=c17 -Wall -Wextra -Werror -g -Og -fno-omit-frame-pointer -fPIC \
                   -fvisibility=hidden -ffreestanding -fno-stack-protector -Ikernel -Ilibrary
# --hash-style: the kernel's loader reads this table of the symbols, and Linux's linker writes only GNU's by itself.
PROGRAM_LDFLAGS := -nostdlib -shared -Wl,-Bsymbolic -Wl,-z,now -Wl,--hash-style=sysv -Wl,--no-undefined
ifneq ($(MEMORY_CHECKS),)
# Before each access, a call to platform/pc/checks.c, which the program gets only when loaded.
PROGRAM_CFLAGS  += -fsanitize=kernel-address --param asan-instrumentation-with-call-threshold=0 \
                   --param asan-stack=0 --param asan-globals=0
PROGRAM_LDFLAGS := $(filter-out -Wl$(comma)--no-undefined,$(PROGRAM_LDFLAGS))
endif
# Linked into each of them.
PROGRAM_COMMON  := $(addprefix $(BUILD)/test/programs/,start.o gcc-calls.o resources.o)
# checked.c only makes sense with MEMORY_CHECKS.
PROGRAMS := $(patsubst %.c,$(BUILD)/%.prog,$(filter-out %/start.c %/gcc-calls.c %/resources.c %/say.c \
              $(if $(MEMORY_CHECKS),,%/checked.c),$(wildcard test/programs/*.c)))

# The test libraries: test/libraries/numbers.c is numbers.1, beside the programs.
LIBRARIES_MADE := $(patsubst test/libraries/%.c,%.1,$(wildcard test/libraries/*.c))
# $(call use-libraries,FOLDER,FILE,LIBRARIES): the program or library FILE of FOLDER names these, in this order.
define use-libraries
$(1)/$(2): private NAMED := $(3)
$(1)/$(2): $(addprefix $(1)/,$(3))
endef
# Which files use which. $(1) is the folder of the programs, of the PC or of the Nano.
define libraries-used
$(call use-libraries,$(1),words.1,numbers.1)
$(call use-libraries,$(1),use-libraries.prog,numbers.1 words.1)
$(call use-libraries,$(1),words-first.prog,words.1 numbers.1)
$(call use-libraries,$(1),own-which.prog,numbers.1 words.1)
$(call use-libraries,$(1),not-named.prog,words.1)
$(call use-libraries,$(1),links.1,base.1)
$(call use-libraries,$(1),again.1,links.1 base.1)
$(call use-libraries,$(1),chain.1,user-test.1 base.1)
$(call use-libraries,$(1),use-links.prog,again.1 links.1 base.1)
$(call use-libraries,$(1),use-one.prog,user-test.1)
$(call use-libraries,$(1),stay-in-library.prog,stay.1)
endef
# ---- The libraries of /rom/lib, and the programs that use them: doc/internals/c-library.md ----

include library/files.mk

# musl's own flags, with -Os, since each running program has its own copy of a library. Never with SANITIZE or
# MEMORY_CHECKS: some functions, such as strlen, read a whole word around the end of a text. Also for library/c/.
LIBRARY_CFLAGS := -std=c99 -nostdinc -ffreestanding -fexcess-precision=standard -frounding-math \
                  -fno-strict-aliasing -D_XOPEN_SOURCE=700 -fPIC -fno-stack-protector -Os -g -Wa,--noexecstack
# $(call musl-headers,FOLDER,PROCESSOR): those that programs get.
musl-headers = -I$(MUSL)/arch/$(2) -I$(MUSL)/arch/generic -I$(1)/lib/include -I$(MUSL)/include
# What depends on the file, $<: others' code isn't written for our warnings, only ours sees the kernel's headers
# (and mallocng and stdio, through our glue.h and getc.h), GCC would turn the loop inside memcpy into a call to memcpy, and what strtol shares
# with scanf stays inside res2h.1, since core.1 has it too, for files and for text.1, as the fnmatch of glob in posix.1. Beside that code is musl's own
# stdio_impl.h, which would be found before ours.
library-file-flags = $(if $(filter third_party/% library/c/adapted/%,$<),-w,-Wall -Wextra -Werror) \
                     $(if $(filter library/% $(MUSL)/src/malloc/mallocng/% $(MUSL)/src/stdio/%,$<),-iquote library/shared -iquote kernel) \
                     $(if $(filter %/memcpy.c %/memmove.c %/memset.c %/memcmp.c,$<),-fno-tree-loop-distribute-patterns) \
                     $(if $(filter $(MUSL)/src/internal/%,$<),-include library/c/adapted/stdio_impl.h) \
                     $(if $(findstring /res2h.1/,$@),$(if $(filter %/intscan.c %/shgetc.c %/no-files.c,$<),-fvisibility=hidden)) \
                     $(if $(findstring /posix.1/,$@),$(if $(filter %/fnmatch.c,$<),-fvisibility=hidden))
# Our own libraries above musl are compiled as programs are, also with MEMORY_CHECKS. They export only what their
# headers say, and get only musl's public headers.
OUR_LIBRARY_CFLAGS := $(filter-out -Ikernel -Ilibrary,$(PROGRAM_CFLAGS:-Og=-Os)) -nostdinc \
                      -iquote library -iquote library/shared -iquote kernel
library-is-ours = $(filter library/res2h/% library/base2h/% library/posix/% library/soundfiles/% library/terminal/% third_party/libvterm/% \
                    library/shared/folder-key.c library/shared/network-entry.c kernel/%,$<)
library-own-flags = $(if $(filter $(LIBRARY_DECODERS),$<),-O2 $(LIBRARY_DECODER_INCLUDES)) \
                        $(if $(filter $(LIBXM_FILES),$<),$(LIBXM_CFLAGS)) \
                        $(if $(filter $(TERMINAL_FILES),$<),-O2 $(TERMINAL_INCLUDES)) \
                        $(if $(filter $(LIBVTERM_FILES),$<),-std=c99 -w) \
                        $(if $(filter library/posix/%,$<),$(ALL_OF_MUSL))
# With _GNU_SOURCE, as the code of posix.1 and ported programs want it, musl's <endian.h> has a warning.
ALL_OF_MUSL := -D_GNU_SOURCE -Wno-parentheses
# The files of library $(1) for processor $(2), and the object of each in folder $(3).
library-files   = $($(1)_FILES) $($(1)_FILES_$(2))
library-objects = $(addprefix $(3)/lib/objects/$(1)/,$(addsuffix .o,$(basename $(call library-files,$(1),$(2)))))

# $(eval $(call library-headers,FOLDER,PROCESSOR)): the two headers that musl makes from others.
define library-headers
$(1)/lib/include/bits/alltypes.h: $(MUSL)/arch/$(2)/bits/alltypes.h.in $(MUSL)/include/alltypes.h.in $(MUSL)/tools/mkalltypes.sed
	@mkdir -p $$(@D)
	sed -f $(MUSL)/tools/mkalltypes.sed $$(filter %.in,$$^) > $$@

$(1)/lib/include/bits/syscall.h: $(MUSL)/arch/$(2)/bits/syscall.h.in
	@mkdir -p $$(@D)
	sed -n -e p -e 's/__NR_/SYS_/p' $$< > $$@
endef

# $(eval $(call library-object-rule,FOLDER,PROCESSOR,COMPILER,LIBRARY,KIND)): its objects from the files .KIND.
define library-object-rule
$(1)/lib/objects/$(4)/%.o: %.$(5) Makefile library/files.mk | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(if $$(library-is-ours),$$(OUR_LIBRARY_CFLAGS) $$(library-own-flags) $$(call musl-headers,$(1),$(2)),$$(LIBRARY_CFLAGS) \
	    $$(library-file-flags) -Ilibrary/c/adapted -I$(MUSL)/arch/$(2) -I$(MUSL)/arch/generic \
	    -I$(MUSL)/src/include -I$(MUSL)/src/internal -I$(1)/lib/include -I$(MUSL)/include) -MMD -MP -c -o $$@ $$<
endef

# $(eval $(call library-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,LIBRARY,AFTER THE FILES)): FOLDER/lib/LIBRARY.
define library-rules
$(foreach kind,c s S,$(eval $(call library-object-rule,$(1),$(2),$(3),$(5),$(kind))))
$(1)/lib/$(5): $(call library-objects,$(5),$(2),$(1)) $(addprefix $(1)/lib/,$($(5)_NEEDS))
	$(3) $$(PROGRAM_LDFLAGS) $(4) -Wl,-soname,$(5) -o $$@ $$^ $(6)
endef

# The test programs that use them, and which, in the order in which their functions are looked for.
LIBRARIES_c-strings := res2h.1
LIBRARIES_c-ends    := core.1 res2h.1
LIBRARIES_c-calculations := res2h.1
LIBRARIES_c-arithmetic   := res2h.1
LIBRARIES_c-memory       := res2h.1
LIBRARIES_c-descriptors  := core.1 base2h.1 res2h.1
LIBRARIES_c-files        := core.1 base2h.1 res2h.1
LIBRARIES_c-answer       := core.1 base2h.1 res2h.1
LIBRARIES_c-average      := core.1 base2h.1 res2h.1
LIBRARIES_c-printf       := core.1 base2h.1 res2h.1
LIBRARIES_c-decimals     := core.1 base2h.1 res2h.1
LIBRARIES_c-time         := core.1 base2h.1 res2h.1
LIBRARIES_c-assert       := core.1 base2h.1 res2h.1
LIBRARIES_c-math         := math.1 core.1 base2h.1 res2h.1
LIBRARIES_c-text         := text.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-descriptors := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-files    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-more-files := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-names    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-users    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-inherit  := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-waits    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-pthreads := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-more-threads := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-sockets  := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-udp      := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-local    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-serve    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-programs := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-signals  := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-terminal := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-vfork    := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-system   := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-echo     := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_posix-cat      := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_sh-typing      := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_c-rare-math    := rare-math.1 math.1 core.1 base2h.1 res2h.1
LIBRARIES_library-res2h  := res2h.1
LIBRARIES_library-paths  := res2h.1
LIBRARIES_try-res2h      := res2h.1
LIBRARIES_soundfiles-wav    := soundfiles.1 res2h.1
LIBRARIES_soundfiles-midi   := soundfiles.1 res2h.1
LIBRARIES_soundfiles-source := res2h.1
LIBRARIES_library-program := base2h.1 res2h.1
LIBRARIES_library-folders := base2h.1 res2h.1
LIBRARIES_library-process := base2h.1 res2h.1
LIBRARIES_library-on-signal := base2h.1 res2h.1
LIBRARIES_library-child   := base2h.1 res2h.1
LIBRARIES_library-in-terminal := base2h.1 res2h.1
LIBRARIES_try-folders     := base2h.1 res2h.1
LIBRARIES_try-process     := base2h.1 res2h.1
LIBRARIES_library-network := base2h.1 res2h.1
LIBRARIES_try-network     := base2h.1 res2h.1
LIBRARIES_try-give        := base2h.1 res2h.1
LIBRARIES_library-wifi    := base2h.1 res2h.1
LIBRARIES_try-wifi        := base2h.1 res2h.1
LIBRARIES_library-bluetooth := base2h.1 res2h.1
LIBRARIES_try-bluetooth     := base2h.1 res2h.1
LIBRARIES_soundfiles-mp3    := soundfiles.1 res2h.1
LIBRARIES_soundfiles-speed  := soundfiles.1 res2h.1
LIBRARIES_soundfiles-mp3-source := res2h.1
LIBRARIES_soundfiles-mod    := soundfiles.1 res2h.1
LIBRARIES_soundfiles-xm     := soundfiles.1 res2h.1
LIBRARIES_soundfiles-xm-math := res2h.1
LIBRARIES_soundfiles-any    := soundfiles.1 res2h.1
LIBRARIES_try-soundfiles    := soundfiles.1 res2h.1
LIBRARIES_library-input   := base2h.1 res2h.1
LIBRARIES_try-input       := base2h.1 res2h.1
LIBRARIES_library-settings := base2h.1 res2h.1
LIBRARIES_try-settings    := base2h.1 res2h.1
LIBRARIES_library-sound   := base2h.1 res2h.1
LIBRARIES_try-sound       := base2h.1 res2h.1
LIBRARIES_library-small   := base2h.1 res2h.1
LIBRARIES_library-whole   := base2h.1 res2h.1
LIBRARIES_try-small       := base2h.1 res2h.1
LIBRARIES_library-communication := base2h.1 res2h.1
LIBRARIES_library-partner := base2h.1 res2h.1
LIBRARIES_try-communication := base2h.1 res2h.1
LIBRARIES_library-threads := base2h.1 res2h.1
LIBRARIES_try-threads     := base2h.1 res2h.1
LIBRARIES_terminal-core   := core.1 base2h.1 res2h.1
LIBRARIES_terminal-speed  := core.1 base2h.1 res2h.1
LIBRARIES_terminal-inside := core.1 base2h.1 res2h.1
LIBRARIES_shell-child     := core.1 base2h.1 res2h.1
C_PROGRAMS := $(patsubst LIBRARIES_%,%,$(filter LIBRARIES_c-% LIBRARIES_posix-% LIBRARIES_library-% LIBRARIES_soundfiles-% LIBRARIES_try-% LIBRARIES_terminal-% LIBRARIES_shell-% LIBRARIES_sh-%,$(.VARIABLES)))
# -fno-builtin: these tests are of the library's functions, not of what GCC does in their place.
C_PROGRAM_CFLAGS = $(filter-out -ffreestanding -Ikernel -Ilibrary,$(PROGRAM_CFLAGS)) -nostdinc -fno-builtin

# $(eval $(call c-start-rule,FOLDER,PROCESSOR,COMPILER,FOLDER OF THE PROGRAMS)): what is linked into each of them, in
# place of test/programs/start.c. Only what is included with "" is looked for in the kernel's folder, which has a
# wait.h too.
define c-start-rule
$(4)/c-start.o: library/c/start.c Makefile | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(C_PROGRAM_CFLAGS) -iquote library/shared -iquote kernel $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<
endef

# This one has mp3.c inside.
$(BUILD)/test/programs/soundfiles-mp3-source.o $(NANO)/programs/soundfiles-mp3-source.o: \
    C_PROGRAM_CFLAGS += $(LIBRARY_DECODER_INCLUDES)

$(BUILD)/test/programs/soundfiles-speed.o $(NANO)/programs/soundfiles-speed.o: test/sound-files/happy-adventure.mp3 \
    test/sound-files/heatwave-cruise.mod test/sound-files/my-street.xm

# The numbers that soundfiles-xm-math compares with, and the square root without a call.
XM_MATH := $(BUILD)/test/soundfiles-xm-math.h
$(XM_MATH): test/programs/soundfiles-xm-math.py
	@mkdir -p $(@D)
	python3 $< > $@
$(BUILD)/test/programs/soundfiles-xm-math.o $(NANO)/programs/soundfiles-xm-math.o: $(XM_MATH)
$(BUILD)/test/programs/soundfiles-xm-math.o $(NANO)/programs/soundfiles-xm-math.o: C_PROGRAM_CFLAGS += -fno-math-errno

# What these compare with, such as: test/programs/c-arithmetic.py writes c-arithmetic.h.
C_TABLES := c-arithmetic c-printf c-decimals c-math c-rare-math c-time c-text
$(C_TABLES:%=$(BUILD)/test/%.h): $(BUILD)/test/%.h: test/programs/%.py
	@mkdir -p $(@D)
	python3 $< > $@
$(foreach name,$(C_TABLES),$(eval $(BUILD)/test/programs/$(name).o $(NANO)/programs/$(name).o: $(BUILD)/test/$(name).h))

# What those of POSIX compare with: the same program, compiled for the PC's own Linux, writes it
# (test/programs/posix-compare.h).
POSIX_PROGRAMS := $(filter posix-%,$(C_PROGRAMS))
$(POSIX_PROGRAMS:%=$(BUILD)/test/posix/%): $(BUILD)/test/posix/%: test/programs/%.c test/programs/posix-compare.h test/programs/posix-children.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=gnu17 -Wall -Wextra -Werror -g -D_GNU_SOURCE -DON_LINUX -pthread -o $@ $<
$(POSIX_PROGRAMS:%=$(BUILD)/test/%-linux.h): $(BUILD)/test/%-linux.h: $(BUILD)/test/posix/%
	@rm -f $@
	$(ON_LINUX_$*) $< </dev/null >$<.txt
	@{ echo 'static const char *const linux_lines[] = {'; sed 's/[\\"]/\\&/g; s/.*/    "&",/' $<.txt; echo '};'; } >$@
# In a terminal, whose other side is this script.
ON_LINUX_posix-terminal := python3 test/programs/posix-terminal.py
$(BUILD)/test/posix-terminal-linux.h: test/programs/posix-terminal.py
$(foreach name,$(POSIX_PROGRAMS),$(eval $(BUILD)/test/programs/$(name).o $(NANO)/programs/$(name).o: C_PROGRAM_CFLAGS += $(ALL_OF_MUSL)))
$(foreach name,$(POSIX_PROGRAMS),$(eval $(BUILD)/test/programs/$(name).o $(NANO)/programs/$(name).o: $(BUILD)/test/$(name)-linux.h))

# Ported too, but with nothing to compare.
$(BUILD)/test/programs/sh-typing.o $(NANO)/programs/sh-typing.o: C_PROGRAM_CFLAGS += $(ALL_OF_MUSL)

# What vfork must put back is most when the compiler keeps the most in registers.
$(BUILD)/test/programs/posix-vfork.o $(NANO)/programs/posix-vfork.o: C_PROGRAM_CFLAGS += -O2

# $(eval $(call c-object-rule,FOLDER,PROCESSOR,COMPILER,FOLDER OF THE PROGRAMS,FILE)): of test/programs/FILE.c.
define c-object-rule
$(4)/$(5).o: test/programs/$(5).c Makefile | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(C_PROGRAM_CFLAGS) -iquote kernel -iquote library -iquote $(BUILD)/test $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<
endef

# $(call library-flags,LIBRARY), for the linker: a program names core.1, text.1 and math.1 only if
# it uses something of them, as c-ends doesn't of core.1.
# A ported one always names posix.1, which has work before main.
library-flags = $(if $(filter core.1 text.1 math.1,$(1)),-Wl$(comma)--as-needed,-Wl$(comma)--no-as-needed) -l:$(1)

# $(eval $(call c-program-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,FOLDER OF THE PROGRAMS,PROGRAM,AFTER THE FILES))
# The try-out programs also have say().
define c-program-rules
$(call c-object-rule,$(1),$(2),$(3),$(5),$(6))

$(5)/$(6).prog: $(5)/$(6).o $(5)/c-start.o $(5)/resources.o $(if $(filter try-%,$(6)),$(5)/say.o) $$(LIBRARIES_$(6):%=$(1)/lib/%)
	$(3) $$(PROGRAM_LDFLAGS) $(4) -o $$@ $$(filter %.o,$$^) -L$(1)/lib $$(foreach name,$$(LIBRARIES_$(6)),$$(call library-flags,$$(name))) $(7)
endef

# $(eval $(call terminal-rules,FOLDER,PROCESSOR,COMPILER,FOLDER OF THE PROGRAMS)): the terminal's core, and the programs
# that it is built into.
define terminal-rules
$(call library-object-rule,$(1),$(2),$(3),terminal,c)

$(4)/terminal-core.prog $(4)/terminal-speed.prog $(1)/bin/terminal: $(TERMINAL_FILES:%.c=$(1)/lib/objects/terminal/%.o)
endef

# All of them: $(call all-library-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,FOLDER OF THE PROGRAMS,AFTER THE FILES)
define all-library-rules
$(eval $(call library-headers,$(1),$(2)))
$(foreach library,$(LIBRARY_NAMES),$(eval $(call library-rules,$(1),$(2),$(3),$(4),$(library),$(6))))
$(eval $(call c-start-rule,$(1),$(2),$(3),$(5)))
$(eval $(call c-object-rule,$(1),$(2),$(3),$(5),say))
$(foreach program,$(C_PROGRAMS),$(eval $(call c-program-rules,$(1),$(2),$(3),$(4),$(5),$(program),$(6))))
$(eval $(call terminal-rules,$(1),$(2),$(3),$(5)))
endef
# -lgcc: what GCC calls for what the processor can't do. On the Nano it can't be in a shared library, and res2h.1 has it.
$(call all-library-rules,$(BUILD),$(shell uname -m),$(CC),,$(BUILD)/test/programs,-lgcc)

LIBRARIES_BUILT := $(LIBRARY_NAMES:%=$(BUILD)/lib/%)

# ---- The programs of /rom/bin: doc/internals/rom.md ----

include programs/tools.mk

# Each folder of programs/ is one, but for that of the tools, and LIBRARIES_<name> says what it uses, as for the test
# programs.
PROGRAM_NAMES  := $(filter-out tools,$(patsubst programs/%/,%,$(wildcard programs/*/)))
# All the files of /rom/bin that are built.
ROM_BIN_NAMES  := $(PROGRAM_NAMES) $(TOOL_NAMES)
LIBRARIES_db   := core.1 base2h.1 res2h.1
LIBRARIES_init := core.1 base2h.1 res2h.1
LIBRARIES_play := soundfiles.1 core.1 base2h.1 res2h.1
LIBRARIES_terminal := core.1 base2h.1 res2h.1
LIBRARIES_shell    := core.1 base2h.1 res2h.1
LIBRARIES_sh       := posix.1 core.1 base2h.1 res2h.1
LIBRARIES_gzip     := posix.1 core.1 base2h.1 res2h.1

ROM_PROGRAM_CFLAGS = $(filter-out -ffreestanding -Ikernel -Ilibrary,$(PROGRAM_CFLAGS:-Og=-Os)) -nostdinc \
                     -iquote kernel -iquote library

# A ported program, with posix.1, sees all that musl's headers have.
ported = $(filter posix.1,$(LIBRARIES_$(1)))

# $(eval $(call rom-program-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,PROGRAM,AFTER THE FILES)): FOLDER/bin/PROGRAM.
define rom-program-rules
$(1)/bin/objects/$(5)/%.o: programs/$(5)/%.c Makefile | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(ROM_PROGRAM_CFLAGS) $(if $(call ported,$(5)),$$(ALL_OF_MUSL)) $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<

$(1)/bin/$(5): $(patsubst programs/%.c,$(1)/bin/objects/%.o,$(wildcard programs/$(5)/*.c)) $(1)/bin/objects/c-start.o $(LIBRARIES_$(5):%=$(1)/lib/%)
	$(3) $$(PROGRAM_LDFLAGS) $(4) -o $$@ $$(filter %.o,$$^) -L$(1)/lib $$(foreach name,$$(LIBRARIES_$(5)),$$(call library-flags,$$(name))) $(6)
endef

# What the shell has of kshell: the line being typed, with the sizes that it gives here, and the codes of a terminal; the
# editor, which gets programs/shell/platform.h in place of the kernel's, and the mode for a long text.
SHELL_TYPING_FILES := kshell/line.c kshell/cable-codes.c kernel/utilities/utf8.c
SHELL_KSHELL_FILES := $(SHELL_TYPING_FILES) kshell/editor.c kshell/less.c kshell/rows.c
SHELL_INCLUDES := -iquote . -iquote programs/shell -iquote kernel -DLINE_BYTES=1000 -DKSHELL_HISTORY_LINES=100

# $(eval $(call shell-rules,FOLDER,PROCESSOR,COMPILER))
define shell-rules
$(1)/bin/objects/shell/%.o: ROM_PROGRAM_CFLAGS := $(SHELL_INCLUDES) $(ROM_PROGRAM_CFLAGS)

$(1)/bin/objects/shell/shared/%.o: %.c Makefile | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(ROM_PROGRAM_CFLAGS) $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<

$(1)/bin/shell: $(SHELL_KSHELL_FILES:%.c=$(1)/bin/objects/shell/shared/%.o)

# init reads its setting as the shell reads a line.
$(1)/bin/init: $(1)/bin/objects/shell/words.o $(1)/bin/objects/shell/shared/kernel/utilities/utf8.o
endef

# $(eval $(call gzip-rules,FOLDER,PROCESSOR,COMPILER)): gzip has zlib inside, and only what it uses of it.
define gzip-rules
$(1)/bin/objects/$(ZLIB)/%.o: $(ZLIB)/%.c Makefile programs/tools.mk | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(ROM_PROGRAM_CFLAGS) $$(ZLIB_CFLAGS) $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<

$(1)/bin/objects/gzip/%.o: ROM_PROGRAM_CFLAGS += -I$(ZLIB)/include
$(1)/bin/gzip: private PROGRAM_LDFLAGS += -Wl,--gc-sections
$(1)/bin/gzip: $(ZLIB_FILES:%.c=$(1)/bin/objects/%.o)
endef

# make itself would call yacc for a .c beside a .y, such as bc.c, which is committed.
%.c: %.y

# $(eval $(call tool-rule,FOLDER,COMPILER,LINKER'S FLAGS,TOOL,AFTER THE FILES)): FOLDER/bin/TOOL, of sbase.
define tool-rule
$(1)/bin/$(4): $(patsubst %.c,$(1)/bin/objects/%.o,$(call sbase-file,$(4))) $(1)/bin/objects/c-start.o $(1)/bin/objects/sbase.a $(TOOL_LIBRARIES:%=$(1)/lib/%)
	$(2) $$(PROGRAM_LDFLAGS) $(3) -Wl,--gc-sections -o $$@ $$(filter %.o %.a,$$^) -L$(1)/lib $$(foreach name,$$(TOOL_LIBRARIES),$$(call library-flags,$$(name))) $(5)
endef

# $(eval $(call own-tool-object-rule,FOLDER,PROCESSOR,COMPILER,FILE)): of FILE.c, for our own tools.
define own-tool-object-rule
$(1)/bin/objects/$(4).o: $(4).c Makefile programs/tools.mk | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(ROM_PROGRAM_CFLAGS) -ffunction-sections -fdata-sections $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<
endef

# $(eval $(call own-tool-rule,FOLDER,COMPILER,LINKER'S FLAGS,TOOL,AFTER THE FILES)): FOLDER/bin/TOOL, of our own.
define own-tool-rule
$(1)/bin/$(4): $(1)/bin/objects/programs/tools/$(4).o $(1)/bin/objects/c-start.o $(1)/bin/objects/own-tools.a $(OWN_TOOL_LIBRARIES:%=$(1)/lib/%)
	$(2) $$(PROGRAM_LDFLAGS) $(3) -Wl,--gc-sections -o $$@ $$(filter %.o %.a,$$^) -L$(1)/lib $$(foreach name,$$(OWN_TOOL_LIBRARIES),$$(call library-flags,$$(name))) $(5)
endef

# $(eval $(call ported-tool-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,TOOL,AFTER THE FILES)): FOLDER/bin/TOOL, of
# PORTED_TOOLS.
define ported-tool-rules
$(1)/bin/objects/ported/$(5)/%.o: %.c Makefile programs/tools.mk | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(ROM_PROGRAM_CFLAGS) $$(TOOL_CFLAGS_$(5)) $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<

$(1)/bin/$(5): $(TOOL_FILES_$(5):%.c=$(1)/bin/objects/ported/$(5)/%.o) $(1)/bin/objects/c-start.o $(TOOL_LIBRARIES:%=$(1)/lib/%)
	$(3) $$(PROGRAM_LDFLAGS) $(4) -Wl,--gc-sections -o $$@ $$(filter %.o,$$^) -L$(1)/lib $$(foreach name,$$(TOOL_LIBRARIES),$$(call library-flags,$$(name))) $(6)
endef

# $(eval $(call tool-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,AFTER THE FILES,ARCHIVER)): all the tools.
define tool-rules
$(1)/bin/objects/$(SBASE)/%.o: $(SBASE)/%.c Makefile programs/tools.mk | $(1)/lib/include/bits/alltypes.h $(1)/lib/include/bits/syscall.h
	@mkdir -p $$(@D)
	$(3) $$(ROM_PROGRAM_CFLAGS) $$(SBASE_CFLAGS) $$(call musl-headers,$(1),$(2)) -MMD -MP -c -o $$@ $$<

$(1)/bin/objects/sbase.a: $(SBASE_SHARED_FILES:%.c=$(1)/bin/objects/%.o)
	$(6) rcs $$@ $$^

$(foreach tool,$(SBASE_TOOLS),$(eval $(call tool-rule,$(1),$(3),$(4),$(tool),$(5))))

$(foreach file,$(OWN_TOOLS:%=programs/tools/%.c) $(OWN_SHARED_FILES),$(eval $(call own-tool-object-rule,$(1),$(2),$(3),$(file:%.c=%))))

$(1)/bin/objects/own-tools.a: $(OWN_SHARED_FILES:%.c=$(1)/bin/objects/%.o)
	$(6) rcs $$@ $$^

$(foreach tool,$(OWN_TOOLS),$(eval $(call own-tool-rule,$(1),$(3),$(4),$(tool),$(5))))

$(foreach tool,$(PORTED_TOOLS),$(eval $(call ported-tool-rules,$(1),$(2),$(3),$(4),$(tool),$(5))))
endef

# All of them: $(call all-rom-program-rules,FOLDER,PROCESSOR,COMPILER,LINKER'S FLAGS,AFTER THE FILES,ARCHIVER)
define all-rom-program-rules
$(eval $(call c-start-rule,$(1),$(2),$(3),$(1)/bin/objects))
$(foreach program,$(PROGRAM_NAMES),$(eval $(call rom-program-rules,$(1),$(2),$(3),$(4),$(program),$(5))))
$(eval $(call shell-rules,$(1),$(2),$(3)))
$(eval $(call gzip-rules,$(1),$(2),$(3)))
$(eval $(call tool-rules,$(1),$(2),$(3),$(4),$(5),$(6)))
endef
$(call all-rom-program-rules,$(BUILD),$(shell uname -m),$(CC),,-lgcc,$(AR))

ROM_PROGRAMS_BUILT := $(ROM_BIN_NAMES:%=$(BUILD)/bin/%)

# The same tools for the PC's own Linux, which test/user/tools.py compares them with.
LINUX_SBASE_TOOLS  := $(SBASE_TOOLS:%=$(BUILD)/tools-linux/%)
LINUX_PORTED_TOOLS := $(PORTED_TOOLS:%=$(BUILD)/tools-linux/%)
LINUX_TOOLS        := $(LINUX_SBASE_TOOLS) $(LINUX_PORTED_TOOLS)
$(BUILD)/tools-linux/objects/%.o: %.c Makefile programs/tools.mk
	@mkdir -p $(@D)
	$(CC) -std=gnu17 -O1 -g $(SBASE_CFLAGS) -DBC_LIBRARY='"$(CURDIR)/$(BC_LIBRARY)"' -MMD -MP -c -o $@ $<
$(foreach tool,$(SBASE_TOOLS),$(eval $(BUILD)/tools-linux/$(tool): $(patsubst %.c,$(BUILD)/tools-linux/objects/%.o,$(call sbase-file,$(tool)))))
$(LINUX_SBASE_TOOLS): $(SBASE_SHARED_FILES:%.c=$(BUILD)/tools-linux/objects/%.o) $(BUILD)/tools-linux/objects/test/tools-linux.o
	$(CC) -Wl,--gc-sections -o $@ $^ -lm

# $(eval $(call linux-tool-rules,TOOL)): one of PORTED_TOOLS.
define linux-tool-rules
$(BUILD)/tools-linux/objects/ported/$(1)/%.o: %.c Makefile programs/tools.mk
	@mkdir -p $$(@D)
	$$(CC) -std=gnu17 -O1 -g $$(TOOL_CFLAGS_$(1)) -MMD -MP -c -o $$@ $$<
$(BUILD)/tools-linux/$(1): $(TOOL_FILES_$(1):%.c=$(BUILD)/tools-linux/objects/ported/$(1)/%.o) $(BUILD)/tools-linux/objects/test/tools-linux.o
endef
$(foreach tool,$(PORTED_TOOLS),$(eval $(call linux-tool-rules,$(tool))))
$(LINUX_PORTED_TOOLS):
	$(CC) -Wl,--gc-sections -o $@ $^ -lm

# What the build puts in both images of /rom, for make-rom.py.
ROM_ADDED := $(foreach name,$(LIBRARY_NAMES),--add lib/$(name)=$(BUILD)/lib/$(name)) \
             $(foreach name,$(ROM_BIN_NAMES),--add bin/$(name)=$(BUILD)/bin/$(name)) \
             --add lib/bc.library=$(BC_LIBRARY)

# The tables of iconv, the same for both platforms.
TABLES_BUILT := $(ICONV_TABLES:%=$(BUILD)/iconv/%)
$(BUILD)/make-iconv-tables: scripts/make-iconv-tables.c library/c/iconv-tables.h $(wildcard $(MUSL)/src/locale/*.h)
	@mkdir -p $(@D)
	$(CC) -Wall -Wextra -Werror -o $@ $<
$(TABLES_BUILT): $(BUILD)/iconv/%: $(BUILD)/make-iconv-tables
	@mkdir -p $(@D)
	$< $* > $@
# $(call add-tables,NAMES), for make-rom.py.
add-tables = $(foreach name,$(1),--add lib/iconv/$(name)=$(BUILD)/iconv/$(name))

# ---- The test programs ----

# For the linker, after the objects. It writes the names in the file, also of those that aren't used.
NAMED_FLAGS = $(if $(NAMED),-Wl$(comma)--no-as-needed -L$(@D) $(addprefix -l:,$(NAMED)))

$(BUILD)/test/programs/%.o $(BUILD)/test/libraries/%.o: CFLAGS = $(PROGRAM_CFLAGS)
# Or GCC would turn memcpy into a call to memcpy.
$(BUILD)/test/programs/gcc-calls.o: CFLAGS = $(PROGRAM_CFLAGS) -fno-builtin -fno-tree-loop-distribute-patterns

object = $(patsubst %.c,$(BUILD)/%.o,$(1))

# What is linked into the libraries of the tests (library/shared/mark.c). $(LIBRARY), of the PC, says its own flags.
$(BUILD)/library/%.o: CFLAGS = $(PROGRAM_CFLAGS)

KERNEL   := $(call object,$(filter-out $(NOT_BUILT),\
              $(wildcard kernel/*.c kernel/audio/*.c kernel/bluetooth/*.c kernel/copy/*.c kernel/fs/*.c kernel/input/*.c kernel/input/layouts/*.c kernel/net/*.c kernel/pc-link/*.c kernel/process/*.c kernel/resolver/*.c kernel/screen/*.c kernel/settings/*.c kernel/utilities/*.c kshell/*.c platform/pc/*.c \
                third_party/fatfs/*.c third_party/monocypher/*.c) platform/shared/edid.c platform/shared/elf-check.c platform/shared/given-memory.c platform/shared/load.c platform/shared/text-grid.c platform/shared/tone.c))
PC_TESTS := $(patsubst %.c,$(BUILD)/%,test/pc/graphics.c test/pc/text-grid.c test/pc/edid.c test/pc/input.c test/pc/input-stream.c test/pc/c-pages.c test/pc/disk.c test/pc/card-folder.c test/pc/partition.c test/pc/fat.c \
              test/pc/fat-write.c test/pc/fs-saving.c test/pc/fs.c test/pc/rtc.c test/pc/nvram.c \
              test/pc/sound.c test/pc/audio.c test/pc/network.c test/pc/network-names.c test/pc/net-tcp.c test/pc/net-servers.c test/pc/net-names.c test/pc/net-udp.c test/pc/net-clock.c test/pc/net-wifi.c \
              test/pc/wifi.c test/pc/bt.c test/pc/bluetooth.c test/pc/bt-found.c test/pc/bt-radio.c test/pc/bt-keyboard.c test/pc/code.c test/pc/console.c \
              test/pc/link.c test/pc/pc-link.c test/pc/introspection.c test/pc/hid.c \
              test/pc/screen.c test/pc/kshell.c test/pc/kshell-screen.c test/pc/kshell-parts.c \
              test/pc/kshell-system.c test/pc/kshell-folders.c test/pc/kshell-contents.c \
              test/pc/kshell-change.c test/pc/kshell-cable.c test/pc/kshell-script.c \
              test/pc/kshell-programs.c test/pc/kshell-keys.c test/pc/kshell-edit.c \
              test/pc/kshell-copy.c test/pc/kshell-date.c test/pc/kshell-network.c \
              test/pc/kshell-pair.c test/pc/play-text.c)
# The part of the program `play` that needs no system, with the PC's own C library.
$(BUILD)/test/pc/play-text: $(BUILD)/programs/play/text.o
$(BUILD)/test/pc/play-text.o $(BUILD)/programs/play/text.o: CFLAGS += -Ilibrary
# It includes library/c/pages.c, which has musl's lock.h.
$(BUILD)/test/pc/c-pages.o: CFLAGS += -iquote library/shared -iquote $(MUSL)/src/internal -Dhidden=
# Not under ThreadSanitizer: they have one thread, and there would take the time of the others.
FILES    := $(BUILD)/test/pc/files $(BUILD)/test/pc/format $(BUILD)/test/pc/fs-cuts $(BUILD)/test/pc/copy-cuts $(BUILD)/test/pc/pc-link-noise \
            $(BUILD)/test/pc/kshell-editor
# Kernel crashes too: not under ThreadSanitizer, and the same with MEMORY_CHECKS.
CRASHED  := $(BUILD)/test/pc/kshell-crash $(BUILD)/test/pc/kshell-format
# Only with MEMORY_CHECKS.
CHECKED  := $(BUILD)/test/pc/checks
# Run by the scripts in test/pc, each with its own checks.
SCRIPTED := $(patsubst %.c,$(BUILD)/%,test/kernel/log.c test/pc/misuse.c \
              test/pc/crash.c test/pc/look-crash.c test/pc/restart.c test/pc/power.c test/pc/off.c test/pc/picture.c test/pc/database-text.c \
              $(if $(SDL3),test/pc/window.c))
SCRIPTS  := test/pc/log.sh test/pc/emulator.sh test/pc/screenshot.sh test/pc/window.sh \
            test/pc/rom.sh test/pc/init.py test/pc/terminal-notice.py test/pc/pc-link.py test/pc/pc-link-tool.sh test/pc/pc-link-files.py \
            test/pc/pc-link-run.sh test/pc/database-text.py test/pc/c-library.sh \
            test/pc/library-names.sh test/pc/c-library-names.sh
# The terminal's core and the rows of its notice, the shell's reading of a line and its typing, and what `sh` does with a line and its typing, alone, with the
# PC's own C library: no kernel, and GCC's checks of memory.
ALONE    := $(BUILD)/test/pc/terminal $(BUILD)/test/pc/notice-rows $(BUILD)/test/pc/shell-words $(BUILD)/test/pc/shell-typing \
            $(BUILD)/test/pc/sh-parts $(BUILD)/test/pc/sh-edit
# Only with the small LIMITS. Run by test/small/memory.sh.
MEASURED := $(BUILD)/test/small/memory
KERNEL_WITHOUT_MAIN := $(filter-out $(BUILD)/kernel/main.o,$(KERNEL))
TEST_OBJECTS := $(KERNEL_WITHOUT_MAIN) $(addprefix $(BUILD)/test/,check.o resource-files.o pc/end.o pc/program-file.o)

# The kernel's own tests aren't in the kernel: each is a library, which the PC sends to an emulator. test/tests.txt
# lists them, and list-tests.py checks that no file is missing there.
TESTS_MADE  := $(BUILD)/tests.made
TEST_LIBRARIES := $(patsubst %.c,$(BUILD)/test-build/%.so,$(wildcard test/platform/*.c test/kernel/*.c \
                    test/kshell/*.c) test/build/fails.c)
# Linked into each of them.
TEST_COMMON := $(addprefix $(BUILD)/test-build/,test/build/entry.o test/check.o test/resource-files.o \
                 test/pc/program-file.o)
# The tests that use the system from the PC, each file in an emulator.
USER_NAMES   := $(patsubst test/%.py,test:%,$(wildcard test/user/*.py))
# For test/run.sh. Only for recipes, after the build, which has already failed if the list is wrong.
BUILD_NAMES   = $$(test/list-tests.py --names | sed 's/^/test:/') $(USER_NAMES)
THREAD_NAMES  = $$(test/list-tests.py --names-threads | sed 's/^/test:/') $(USER_NAMES)

# Changes only when the version does, so that main.c, rom.c and kshell.c aren't compiled every time.
VERSION := $(shell git describe --always --dirty 2>/dev/null || echo unknown)

.PHONY: all run screenshot test test-threads run-thread-tests test-memory run-memory-tests \
        test-small run-small-tests small-tests test-small-build \
        test-all test-build thread-tests test-threads-build memory-tests test-memory-build \
        clean FORCE nano nano-tests nano-flash nano-log nano-kshell nano-test nano-speed
.SECONDARY:

all: $(BUILD)/emulator $(BUILD)/rom.img $(BUILD)/libpc-link.so

# --build-id: how a test knows its kernel.
$(BUILD)/emulator: $(KERNEL)
	$(CC) $(LDFLAGS) -Wl,--build-id=sha1 -o $@ $^ $(SDL3_LIBS)

# The packet code for Python (scripts/pc_link), which isn't built with SANITIZE. -Bsymbolic: Python
# may have another crc32, zlib's.
LIBRARY := $(addprefix $(BUILD)/library/,kernel/pc-link/packet.o kernel/pc-link/connection.o \
             kernel/pc-link/signatures.o kernel/crc32.o kernel/error.o scripts/pc_link/library.o \
             platform/shared/text-grid.o kernel/utilities/font.o)
$(LIBRARY): CFLAGS := $(filter-out $(SANITIZE),$(CFLAGS)) -fPIC
$(BUILD)/library/scripts/pc_link/library.o: CFLAGS += -Iplatform/shared

$(BUILD)/libpc-link.so: $(LIBRARY)
	$(CC) -shared -Wl,-Bsymbolic -o $@ $^

$(BUILD)/library/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

$(addprefix $(BUILD)/,kernel/main.o kernel/rom.o kshell/kshell.o): $(BUILD)/version.h

$(BUILD)/version.h $(NANO)/version.h: FORCE
	@mkdir -p $(@D)
	@echo '#define VERSION "$(VERSION)"' | cmp -s - $@ || echo '#define VERSION "$(VERSION)"' > $@

# The files of /rom. Made every time, but the script writes it only if something changed.
$(BUILD)/rom.img: $(LIBRARIES_BUILT) $(ROM_PROGRAMS_BUILT) $(TABLES_BUILT) FORCE
	@mkdir -p $(@D)
	@scripts/make-rom.py --version '$(VERSION)' $(ROM_ADDED) $(call add-tables,$(ICONV_TABLES)) rom $@

# The tests' own. iconv doesn't find hkscs, until test/kernel/c-text.c puts it on the card.
$(BUILD)/test/kernel/rom.img: $(BUILD)/test/rom.made $(LIBRARIES_BUILT) $(ROM_PROGRAMS_BUILT) $(TABLES_BUILT) FORCE
	@mkdir -p $(@D)
	@scripts/make-rom.py --version '$(VERSION)' $(ROM_ADDED) $(call add-tables,$(filter-out hkscs,$(ICONV_TABLES))) \
	    --add lib/hkscs=$(BUILD)/iconv/hkscs --header $(BUILD)/rom-table.h $(BUILD)/test/rom $@

# Written with the image. The test checks that it has the image it was built for.
$(BUILD)/rom-table.h: $(BUILD)/test/kernel/rom.img ;
$(BUILD)/test-build/test/kernel/rom.o: $(BUILD)/rom-table.h

$(BUILD)/test/rom.made: test/make-rom.sh rom/settings/system rom/bin $(wildcard test/sound-files/*) $(BUILD)/test/programs/user-test.1
	test/make-rom.sh $(@D)/rom $(BUILD)/test/programs/user-test.1
	@touch $@

# make run DIR=<path> uses another folder than ~/.two-of-hearts; WINDOW=1 opens the window;
# CARD=<path> is the SD card, a folder or an image, in place of the folder sd in DIR; NO_CARD=1
# starts without one; ROM=<file> is another image of /rom;
# NO_KEYBOARD=1 leaves out the keyboard; NO_INIT=1 doesn't start init. SOUND_FILE=<file> gets the sound;
# PROGRAM=<name> starts one of test/programs; PORT_OFFSET=<n> is added to the low ports.
run: all $(PROGRAM:%=$(BUILD)/test/programs/%.prog)
	@$(BUILD)/emulator $(if $(DIR),--dir '$(DIR)') $(if $(CARD),--card '$(CARD)') $(if $(NO_CARD),--no-card) $(if $(NO_KEYBOARD),--no-keyboard) $(if $(NO_INIT),--no-init) \
	    $(if $(ROM),--rom '$(ROM)') $(if $(SOUND_FILE),--sound-file '$(SOUND_FILE)') $(if $(WINDOW),--window) \
	    $(if $(PORT_OFFSET),--port-offset '$(PORT_OFFSET)') \
	    $(PROGRAM:%=--program '$(BUILD)/test/programs/%.prog')

# make screenshot, with the same DIR, saves what a running emulator shows.
screenshot:
	@scripts/screenshot.sh $(if $(DIR),'$(DIR)')

# Each test is a program with its own kernel_main.
$(PC_TESTS) $(FILES) $(CRASHED) $(CHECKED) $(SCRIPTED) $(MEASURED): %: %.o $(TEST_OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(SDL3_LIBS)

ALONE_CHECKS  := -fsanitize=address,undefined -fno-sanitize-recover=all
alone-objects  = $(patsubst %.c,$(BUILD)/alone/%.o,$(1))
$(BUILD)/alone/%.o: %.c Makefile library/files.mk
	@mkdir -p $(@D)
	$(CC) $(filter-out $(SANITIZE),$(CFLAGS)) -Ilibrary $(TERMINAL_INCLUDES) $(if $(filter third_party/%,$<),-std=c99 -w) \
	    $(ALONE_CHECKS) -MMD -MP -c -o $@ $<

$(BUILD)/test/pc/terminal: $(call alone-objects,test/pc/terminal.c $(TERMINAL_FILES))
# The test decides when there is no memory.
$(BUILD)/test/pc/terminal: ALONE_LDFLAGS := -Wl,--wrap=malloc,--wrap=calloc
$(BUILD)/test/pc/notice-rows: $(call alone-objects,test/pc/notice-rows.c programs/terminal/notice-rows.c kernel/utilities/utf8.c)
$(BUILD)/test/pc/shell-words: $(call alone-objects,test/pc/shell-words.c programs/shell/words.c)
$(BUILD)/test/pc/shell-typing: $(call alone-objects,test/pc/shell-typing.c $(SHELL_TYPING_FILES))
$(BUILD)/alone/test/pc/shell-typing.o $(BUILD)/alone/kshell/%.o: CFLAGS += $(SHELL_INCLUDES)
$(BUILD)/test/pc/sh-parts: $(call alone-objects,test/pc/sh-parts.c $(wildcard programs/sh/sh_*.c))
$(BUILD)/test/pc/sh-edit: $(call alone-objects,test/pc/sh-edit.c programs/sh/sh_edit.c programs/sh/sh_complete.c)
$(BUILD)/alone/test/pc/sh-parts.o $(BUILD)/alone/test/pc/sh-edit.o $(BUILD)/alone/programs/sh/%.o: CFLAGS += -D_GNU_SOURCE
$(ALONE):
	@mkdir -p $(@D)
	$(CC) $(ALONE_CHECKS) $(ALONE_LDFLAGS) -o $@ $^

# What only the Nano's drivers use, tested here.
$(BUILD)/test/pc/hid: $(call object,$(wildcard platform/shared/*.c))
$(BUILD)/test/pc/hid.o: CFLAGS += -Iplatform/shared
$(BUILD)/test/pc/bt-found: $(BUILD)/platform/nano/bt-found.o
$(BUILD)/test/pc/bt-found.o: CFLAGS += -Iplatform/nano
# With other names, since the emulator has a driver bt too.
NANO_BT := $(addprefix $(BUILD)/platform/nano/,bt.o bt-found.o bt-paired.o bt-pairing.o)
$(BUILD)/test/pc/bt-radio: $(NANO_BT)
NANO_HID := $(addprefix $(BUILD)/platform/nano/,bt-hid.o bt-keyboard.o)
$(BUILD)/test/pc/bt-keyboard: $(NANO_HID) $(call object,$(wildcard platform/shared/hid-*.c))
$(NANO_HID): CFLAGS += -Iplatform/shared
$(NANO_BT) $(NANO_HID) $(BUILD)/test/pc/bt-radio.o $(BUILD)/test/pc/bt-keyboard.o: CFLAGS += -Iplatform/nano -Dbt_driver=nano_bt_driver -Dbt_init=nano_bt_init

# -Bsymbolic: its own functions, even if the kernel has others with the same names.
$(BUILD)/test-build/%.so: $(BUILD)/test-build/%.o $(TEST_COMMON)
	$(CC) $(LDFLAGS) -shared -Wl,-Bsymbolic -o $@ $^

$(BUILD)/test-build/test/pc/%.o: CFLAGS += -D_GNU_SOURCE
$(BUILD)/test-build/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -fPIC -Dkernel_main=test_main -MMD -MP -c -o $@ $<

# The files that are sent. Each says which emulator it is for, so another emulator makes them all again.
$(TESTS_MADE): $(BUILD)/emulator $(TEST_LIBRARIES) test/tests.txt test/list-tests.py scripts/make-tests.py
	@test/list-tests.py --files >/dev/null
	scripts/make-tests.py $(BUILD)/emulator $(BUILD)/test-build $(BUILD)/tests
	@touch $@

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

# Programs that can't be loaded: they call a function that they don't have.
$(foreach folder,$(BUILD)/test/programs $(NANO)/programs,$(folder)/undefined.prog $(folder)/not-named.prog): \
    private PROGRAM_LDFLAGS := $(filter-out -Wl$(comma)--no-undefined,$(PROGRAM_LDFLAGS))

$(BUILD)/test/programs/%.prog: $(BUILD)/test/programs/%.o $(PROGRAM_COMMON)
	$(CC) $(PROGRAM_LDFLAGS) -o $@ $(filter-out %.1,$^) $(NAMED_FLAGS)

$(BUILD)/test/programs/%.1: $(BUILD)/test/libraries/%.o $(addprefix $(BUILD)/,library/shared/mark.o test/programs/gcc-calls.o)
	@mkdir -p $(@D)
	$(CC) $(PROGRAM_LDFLAGS) -Wl,-soname,$(@F) -o $@ $(filter-out %.1,$^) $(NAMED_FLAGS)

$(eval $(call libraries-used,$(BUILD)/test/programs))
# With the programs, whoever builds those.
PROGRAMS += $(addprefix $(BUILD)/test/programs/,$(LIBRARIES_MADE))

# The files that they need, besides the programs.
TEST_FILES := $(BUILD)/test/kernel/rom.img

# What the tests find in their environment.
TEST_ENVIRONMENT := BUILD=$(BUILD) PROGRAMS=$(BUILD)/test/programs SANITIZE=$(SANITIZE) \
                    PC_LINK_LIBRARY=$(BUILD)/libpc-link.so

# Each suite has a target that only builds it, so that test-all can time the two apart.
test-build: all $(TEST_FILES) $(TESTS_MADE) $(PC_TESTS) $(ALONE) $(FILES) $(CRASHED) $(SCRIPTED) $(PROGRAMS) $(LINUX_TOOLS)

test: test-build
	@$(TEST_ENVIRONMENT) test/run.sh $(BUILD_NAMES) $(PC_TESTS) $(ALONE) $(FILES) $(CRASHED) $(SCRIPTS) test/pc/crashes.sh \
	    test/pc/calls.sh test/pc/board-lock.sh

# The same under ThreadSanitizer, which finds data that two threads use without a lock.
# Without the crashes, which it would report as its own.
THREADS := --no-print-directory BUILD=build/pc-threads SANITIZE=-fsanitize=thread

test-threads:
	@$(MAKE) $(THREADS) run-thread-tests

test-threads-build:
	@$(MAKE) $(THREADS) thread-tests

thread-tests: all $(TEST_FILES) $(TESTS_MADE) $(PC_TESTS) $(SCRIPTED) $(PROGRAMS)

run-thread-tests: thread-tests
	@$(TEST_ENVIRONMENT) test/run.sh $(THREAD_NAMES) $(PC_TESTS) $(SCRIPTS)

# The same with programs that check each access to memory: one that isn't to their own is a crash.
# Without the kernel's crashes, where nothing changes.
MEMORY := --no-print-directory BUILD=build/pc-memory MEMORY_CHECKS=1

test-memory:
	@$(MAKE) $(MEMORY) run-memory-tests

test-memory-build:
	@$(MAKE) $(MEMORY) memory-tests

memory-tests: all $(TEST_FILES) $(TESTS_MADE) $(PC_TESTS) $(FILES) $(CHECKED) $(SCRIPTED) $(PROGRAMS) $(LINUX_TOOLS)

run-memory-tests: memory-tests
	@$(TEST_ENVIRONMENT) test/run.sh $(BUILD_NAMES) $(PC_TESTS) $(FILES) $(CHECKED) $(SCRIPTS) test/pc/calls.sh

# Whether the kernel works with the memory of a small microcontroller, and stays within its budget.
SMALL := --no-print-directory BUILD=build/pc-small LIMITS=test/small

test-small:
	@$(MAKE) $(SMALL) run-small-tests

test-small-build:
	@$(MAKE) $(SMALL) small-tests

small-tests: all $(MEASURED) $(BUILD)/test/programs/hello.prog

run-small-tests: small-tests
	@$(TEST_ENVIRONMENT) KERNEL_OBJECTS='$(filter-out $(BUILD)/platform/%,$(KERNEL))' \
	    test/run.sh test/small/memory.sh test/small/works.py

# All the suites, the board's too, with the times of building and of testing apart.
test-all:
	@test/all.sh

# ---- The board. Only these need ESP-IDF ----

IDF_PATH ?= $(HOME)/esp/esp-idf
PORT     ?= /dev/ttyACM0
ESPBAUD  ?= 3000000
export IDF_PATH ESPBAUD
export IDF_CCACHE_ENABLE = 1

# Loading IDF takes a few seconds: skip it when the shell already has it.
IDF_ENV = { command -v idf.py || . $(IDF_PATH)/export.sh; } > /dev/null

empty :=
space := $(empty) $(empty)
NANO_OPTIONS := bringup/sdkconfig.common platform/nano/sdkconfig.defaults

# PROTECTION=0, for nano, nano-flash, nano-tests and nano-test, builds the kernel without memory
# protection: programs can then touch all of the memory.
PROTECT_PROGRAMS := $(if $(filter 0,$(PROTECTION)),0,1)

# What the image of /rom has besides the folder rom: PATH=FILE, as make-rom.py takes it.
NANO_ROM_FILES := $(foreach name,$(LIBRARY_NAMES),lib/$(name)=$(CURDIR)/$(NANO)/lib/small/$(name)) \
                  $(foreach name,$(ROM_BIN_NAMES),bin/$(name)=$(CURDIR)/$(NANO)/bin/small/$(name)) \
                  lib/bc.library=$(CURDIR)/$(BC_LIBRARY) \
                  $(foreach name,$(ICONV_TABLES),lib/iconv/$(name)=$(CURDIR)/$(BUILD)/iconv/$(name))

# $(call idf,PROJECT,FOLDER,ACTIONS): IDF's build tool. IDF keeps the options it has already
# written, so they are deleted when ours are newer.
idf = $(IDF_ENV) && { \
        for file in $(NANO_OPTIONS); do \
            [ $$file -ot $(NANO)/$(2)/sdkconfig ] || rm -f $(NANO)/$(2)/sdkconfig; \
        done; \
        idf.py -C $(1) -B $(NANO)/$(2) -DSDKCONFIG=$(CURDIR)/$(NANO)/$(2)/sdkconfig \
            -DPROTECT_PROGRAMS=$(PROTECT_PROGRAMS) -DROM_FILES="$(subst $(space),;,$(NANO_ROM_FILES))" \
            -DSDKCONFIG_DEFAULTS="$(subst $(space),;,$(addprefix $(CURDIR)/,$(NANO_OPTIONS)))" $(3); }

nano: $(NANO)/version.h $(NANO)/lib.made $(NANO)/bin.made $(TABLES_BUILT)
	@$(call idf,platform/nano,os,build)
	@$(IDF_ENV) && scripts/check-modules.sh $(NANO)/os/two-of-hearts.elf

# Before what uses the board, in the same shell. It marks the board as in use, until the last program that the
# shell starts ends, and only then looks at the lock: scripts/board-lock.sh take --now counts on that order.
USE_BOARD = exec 9>>"$$(scripts/board-lock.sh folder)/TEST.using" && flock -s 9 && scripts/board-lock.sh check

# The lock of the board is looked at after the build, which may take minutes.
nano-flash: nano
	@$(USE_BOARD) && $(call idf,platform/nano,os,-p $(PORT) flash)

# Resets the board and shows its log until Ctrl-C.
nano-log: $(BUILD)/libpc-link.so
	@$(IDF_ENV) && python scripts/pc-link.py --nano --port $(PORT) reset --log

# Kshell on the board, from here. Doesn't reset it.
nano-kshell: $(BUILD)/libpc-link.so
	@$(IDF_ENV) && python scripts/pc-link.py --nano --port $(PORT) kshell

# The test programs for the board, linked like the PC's. relro, because this linker doesn't do it
# unless told: what only the loader fills in can then be told from the variables.
NANO_PROGRAMS   := $(patsubst test/programs/%.c,$(NANO)/programs/%.prog,\
                     $(filter-out %/start.c %/gcc-calls.c %/resources.c %/say.c %/checked.c,$(wildcard test/programs/*.c)))
NANO_PROGRAMS   += $(addprefix $(NANO)/programs/,$(LIBRARIES_MADE))
NANO_PROGRAM_CC := riscv32-esp-elf-gcc -march=rv32imafc_zicsr_zifencei -mabi=ilp32f

$(NANO)/programs/%.o: test/programs/%.c
	$(NANO_PROGRAM_CC) $(PROGRAM_CFLAGS) $(if $(filter gcc-calls,$*),-fno-builtin -fno-tree-loop-distribute-patterns) -c -o $@ $<

$(NANO)/programs/library/%.o: library/%.c
	@mkdir -p $(@D)
	$(NANO_PROGRAM_CC) $(PROGRAM_CFLAGS) -c -o $@ $<

# Without max-page-size, 4 to 8 KB would be lost in memory between the code and the variables of each file.
NANO_PROGRAM_LDFLAGS := -Wl,-z,relro -Wl,-z,max-page-size=128

$(NANO)/programs/%.prog: $(NANO)/programs/%.o $(addprefix $(NANO)/programs/,start.o gcc-calls.o resources.o)
	$(NANO_PROGRAM_CC) $(PROGRAM_LDFLAGS) $(NANO_PROGRAM_LDFLAGS) -o $@ $(filter-out %.1,$^) $(NAMED_FLAGS)

$(NANO)/programs/libraries/%.o: test/libraries/%.c
	@mkdir -p $(@D)
	$(NANO_PROGRAM_CC) $(PROGRAM_CFLAGS) -c -o $@ $<

$(NANO)/programs/%.1: $(NANO)/programs/libraries/%.o $(NANO)/programs/library/shared/mark.o $(NANO)/programs/gcc-calls.o
	$(NANO_PROGRAM_CC) $(PROGRAM_LDFLAGS) $(NANO_PROGRAM_LDFLAGS) -Wl,-soname,$(@F) -o $@ $(filter-out %.1,$^) $(NAMED_FLAGS)

$(eval $(call libraries-used,$(NANO)/programs))

$(call all-library-rules,$(NANO),riscv32,$(NANO_PROGRAM_CC),$(NANO_PROGRAM_LDFLAGS),$(NANO)/programs)

$(call all-rom-program-rules,$(NANO),riscv32,$(NANO_PROGRAM_CC),$(NANO_PROGRAM_LDFLAGS),,riscv32-esp-elf-ar)

# The functions of GCC's library that core.1 and rare-math.1 have for long double. There they are hidden, so each is
# under another name here, which library/c/long-double.c and long-double-arithmetic.c call. Three files have a second
# name for the same function.
$(NANO)/lib/core.1: $(LONG_DOUBLE:%=$(NANO)/lib/objects/libgcc/%.o)
$(NANO)/lib/rare-math.1: $(LONG_DOUBLE_ARITHMETIC:%=$(NANO)/lib/objects/libgcc/%.o)
$(NANO)/lib/objects/libgcc/%.o: Makefile library/files.mk
	@mkdir -p $(@D)
	riscv32-esp-elf-ar p "$$($(NANO_PROGRAM_CC) -print-libgcc-file-name)" $*.o > $(@D)/$*.hidden
	riscv32-esp-elf-objcopy $(foreach name,$* netf2 gttf2 lttf2,--redefine-sym __$(name)=libgcc__$(name)) $(@D)/$*.hidden $@

# Another make, so that IDF is loaded once for all of them.
.PHONY: nano-programs nano-libraries nano-rom-programs
nano-programs: $(NANO_PROGRAMS)

nano-libraries: $(LIBRARY_NAMES:%=$(NANO)/lib/%)

nano-rom-programs: $(ROM_BIN_NAMES:%=$(NANO)/bin/%)

# In lib/small, those for the image of /rom. addr2line needs the others.
$(NANO)/lib.made: Makefile library/files.mk $(shell find library/c library/res2h library/base2h library/posix library/soundfiles library/shared third_party/minimp3 third_party/micromod third_party/libxm $(MUSL) $(COMPILER_RT) -type f) $(wildcard kernel/*.h) kernel/error.c
	@mkdir -p $(NANO)/lib/small
	@$(IDF_ENV) && $(MAKE) --no-print-directory nano-libraries && \
	    for name in $(LIBRARY_NAMES); do riscv32-esp-elf-strip -g -o $(NANO)/lib/small/$$name $(NANO)/lib/$$name || exit 1; done
	@touch $@

# The same for the programs of /rom/bin.
$(NANO)/bin.made: Makefile $(shell find programs $(SBASE) $(ZLIB) -type f) $(wildcard kernel/*.h kshell/*.h library/terminal/*.[ch]) $(SHELL_KSHELL_FILES) $(TERMINAL_FILES) $(NANO)/lib.made
	@mkdir -p $(NANO)/bin/small
	@$(IDF_ENV) && $(MAKE) --no-print-directory nano-rom-programs && \
	    for name in $(ROM_BIN_NAMES); do riscv32-esp-elf-strip -o $(NANO)/bin/small/$$name $(NANO)/bin/$$name || exit 1; done
	@touch $@

$(NANO)/programs.made: Makefile $(wildcard test/programs/*.[ch] test/programs/*.py test/sound-files/*.mp3 test/sound-files/*.mod test/sound-files/*.xm test/libraries/*.[ch] kernel/*.h library/terminal/*.[ch]) $(TERMINAL_FILES) $(NANO)/lib.made
	@rm -rf $(NANO)/programs && mkdir -p $(NANO)/programs
	@$(IDF_ENV) && $(MAKE) --no-print-directory nano-programs && mkdir $(NANO)/programs/small && \
	    for file in $(NANO)/programs/*.prog $(NANO)/programs/*.1; do riscv32-esp-elf-strip -o $(NANO)/programs/small/$${file##*/} $$file || exit 1; done
	@touch $@

# The kernel's tests for the board, each in one object, which scripts/pc-link.py links for the address where the kernel
# puts it. Compiled as the kernel is, but a printf must not become puts, which the kernel doesn't have.
NANO_TEST_FILES   := $(shell test/list-tests.py --nano --files) test/build/fails.c
NANO_TEST_OBJECTS := $(NANO_TEST_FILES:%.c=$(NANO)/test-objects/%.o)
NANO_TEST_COMMON  := $(patsubst %.c,$(NANO)/test-objects/common/%.o,\
                       test/check.c test/resource-files.c test/build/entry.c test/nano/program-file.c)
NANO_TEST_CC       = riscv32-esp-elf-gcc @$(NANO)/test-objects/flags -I$(CURDIR)/test -Dkernel_main=test_main -fno-builtin-printf

$(NANO)/test-objects/flags: $(NANO)/os/compile_commands.json scripts/compile-flags.py
	@mkdir -p $(@D)
	@scripts/compile-flags.py $< kernel/main.c > $@.new
	@if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi

$(NANO)/test-objects/common/%.o: %.c $(NANO)/test-objects/flags
	@mkdir -p $(@D)
	$(NANO_TEST_CC) -MMD -MP -c -o $@ $<

$(NANO)/test-objects/alone/%.o: %.c $(NANO)/test-objects/flags
	@mkdir -p $(@D)
	$(NANO_TEST_CC) -MMD -MP -c -o $@ $<

# They have the name and the password of a real network inside, when there is one.
$(addprefix $(NANO)/test-objects/alone/test/nano/,wifi.o net.o network-speed.o net-speed.o): $(wildcard bringup/wifi/network.txt)

$(NANO)/test-objects/test/%.o: $(NANO)/test-objects/alone/test/%.o $(NANO_TEST_COMMON) $(NANO)/programs.made scripts/embed-programs.py
	@mkdir -p $(@D)
	@scripts/embed-programs.py $< $(NANO)/programs/small $(@:.o=.S)
	@riscv32-esp-elf-gcc -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -c -o $(@:.o=.programs.o) $(@:.o=.S)
	riscv32-esp-elf-ld -melf32lriscv -r -o $@ $< $(NANO_TEST_COMMON) $(@:.o=.programs.o)

.PHONY: nano-test-objects
nano-test-objects: $(NANO_TEST_OBJECTS)
.SECONDARY: $(NANO_TEST_OBJECTS:$(NANO)/test-objects/%=$(NANO)/test-objects/alone/%)

nano-tests: nano $(NANO)/programs.made
	@$(IDF_ENV) && $(MAKE) --no-print-directory nano-test-objects

# make nano-test TESTS="lock queue" runs only those, and all that start with these names.
NANO_TEST = @$(IDF_ENV) && python scripts/pc-link.py --nano --port $(PORT) test

nano-test: nano-tests $(BUILD)/libpc-link.so
	$(NANO_TEST) $(TESTS)

# How fast the network is through the driver, over Wi-Fi, against this PC. ARGS=--damage tests its checker,
# ARGS=--stalled shows what data that nobody reads costs, and ARGS=--net measures the same through /net.
nano-speed: nano-tests $(BUILD)/libpc-link.so
	@scripts/board-lock.sh check
	@$(IDF_ENV) && python test/nano/network-speed.py --port $(PORT) $(ARGS)

# The two halves of it, so that test-all can time them apart.
nano-test-flash: nano-tests $(BUILD)/libpc-link.so
	$(NANO_TEST) --flash

nano-test-run:
	$(NANO_TEST)

clean:
	rm -rf build

-include $(shell find $(BUILD) $(NANO)/test-objects $(NANO)/lib $(NANO)/bin -name '*.d' 2>/dev/null)
