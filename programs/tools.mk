# The tools of /rom/bin that are one program each, such as ls and grep: their names, and where their files are. The
# Makefile includes it, and has the rules. Description: doc/internals/rom.md, "The tools".

# From third_party/sbase: each is the file of the same name, but for install, which is xinstall.c.
SBASE := third_party/sbase
SBASE_TOOLS := basename bc cal cat chmod cksum cmp cols comm cp cut date dc dd dirname du echo ed env expand expr \
               false find fold getconf grep head hostname install join kill ln logger logname ls md5sum mkdir mktemp \
               mv nice nl nohup od paste pathchk printenv printf pwd readlink renice rev rm rmdir sed seq setsid \
               sha1sum sha256sum sha512sum sleep sort split sponge strings sync tail tar tee test time touch tr true \
               tsort tty uname unexpand uniq unlink uudecode uuencode wc which whoami xargs yes
sbase-file = $(SBASE)/$(if $(filter install,$(1)),xinstall,$(1)).c
# What they share. In an archive, so that each has only what it uses.
SBASE_SHARED_FILES := $(wildcard $(SBASE)/libutil/*.c $(SBASE)/libutf/*.c)

# The names as its own Makefile has them. Others' code isn't written for our warnings.
SBASE_CFLAGS := -w -D_DEFAULT_SOURCE -D_NETBSD_SOURCE -D_BSD_SOURCE -D_XOPEN_SOURCE=700 -D_FILE_OFFSET_BITS=64 \
                -ffunction-sections -fdata-sections -include programs/tools/port.h

# What bc reads with -l. The tools for the PC's Linux read it where it is.
BC_LIBRARY := $(SBASE)/bc.library

# Our own, each one file of programs/tools. They share common.c and a few files of the kernel and the libraries, in an archive
# too, and name fewer libraries.
OWN_TOOLS := base64 clear df file ps stat uptime
OWN_SHARED_FILES := programs/tools/common.c kernel/utilities/utf8.c library/shared/folder-key.c
OWN_TOOL_LIBRARIES := core.1 base2h.1 res2h.1

# From elsewhere, one program each of several files. For each tool: TOOL_FILES_<name> and TOOL_CFLAGS_<name>.
PORTED_TOOLS := vi

# neatvi, without its client of servers for programming languages.
TOOL_FILES_vi  := $(wildcard third_party/neatvi/*.c) programs/tools/vi-without-lsp.c
TOOL_CFLAGS_vi := -w -D_DEFAULT_SOURCE -iquote . -ffunction-sections -fdata-sections -include programs/tools/port.h

# All of them. The images of the board, of the emulator and of the tests have these.
TOOL_NAMES := $(SBASE_TOOLS) $(OWN_TOOLS) $(PORTED_TOOLS)
# Of others'. Each names only those that it uses, but for posix.1.
TOOL_LIBRARIES := posix.1 text.1 math.1 core.1 base2h.1 res2h.1

# What programs/gzip has of third_party/zlib. Z_TESTW=0: the checksum has one small table and not five, for 4.5 KB less
# on the Nano.
ZLIB := third_party/zlib
ZLIB_FILES := $(patsubst %,$(ZLIB)/src/%.c,adler32 crc32 deflate inflate inftrees inffast trees zutil gzlib gzread gzwrite gzclose)
ZLIB_CFLAGS := -w -I$(ZLIB)/include -DHAVE_UNISTD_H -DHAVE_STDARG_H -DZ_TESTW=0 -D_POSIX_C_SOURCE=200809L -ffunction-sections -fdata-sections
