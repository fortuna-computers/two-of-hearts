# The libraries of /rom/lib, and the files that each is made of: NAME_FILES on both platforms, and
# NAME_FILES_<processor> only on that one. The Makefile includes it.
# How they are built: doc/internals/c-library.md.

# NAME_NEEDS: the other libraries that it calls, which come before it here.
LIBRARY_NAMES := res2h.1 base2h.1 core.1 soundfiles.1

MUSL := third_party/musl
COMPILER_RT := third_party/compiler-rt

# The files with a decoder of others inside: compiled with -O2, since they take time while a program plays, and
# where to find the decoders, whose warnings aren't ours.
LIBXM_FILES              := $(addprefix library/soundfiles/,libxm-xm.c libxm-load.c libxm-play.c)
LIBRARY_DECODERS         := $(addprefix library/soundfiles/,mp3.c mod.c xmfile.c) $(LIBXM_FILES)
LIBRARY_DECODER_INCLUDES := -isystem third_party/minimp3 -isystem third_party/micromod -isystem third_party/libxm \
                            -isystem library/soundfiles/xm-compat
# libxm is C23. -fno-math-errno: a square root is then one instruction, without a call to sqrtf, which isn't there.
LIBXM_CFLAGS             := -std=gnu23 -w -fno-math-errno

# What goes in every library.
LIBRARY_SHARED := library/shared/gate.c library/shared/mark.c

res2h.1_FILES := $(LIBRARY_SHARED) \
    $(addprefix library/res2h/,stream.c block.c database.c resource.c by-path.c create.c) \
    library/shared/folder-key.c kernel/error.c \
    $(addprefix $(MUSL)/src/string/,bcmp.c bcopy.c bzero.c explicit_bzero.c index.c memccpy.c memchr.c memcmp.c \
        memcpy.c memmem.c memmove.c mempcpy.c memrchr.c memset.c rindex.c stpcpy.c stpncpy.c strcasecmp.c \
        strcasestr.c strcat.c strchr.c strchrnul.c strcmp.c strcpy.c strcspn.c strdup.c strerror_r.c strlcat.c strlcpy.c \
        strlen.c strncasecmp.c strncat.c strncmp.c strncpy.c strndup.c strnlen.c strpbrk.c strrchr.c strsep.c strsignal.c \
        strspn.c strstr.c strtok.c strtok_r.c strverscmp.c swab.c) \
    $(addprefix $(MUSL)/src/ctype/,__ctype_b_loc.c __ctype_get_mb_cur_max.c __ctype_tolower_loc.c \
        __ctype_toupper_loc.c isalnum.c isalpha.c isascii.c isblank.c iscntrl.c isdigit.c isgraph.c islower.c \
        isprint.c ispunct.c isspace.c isupper.c isxdigit.c toascii.c tolower.c toupper.c) \
    $(MUSL)/src/errno/strerror.c library/c/errno.c \
    $(MUSL)/src/locale/__lctrans.c $(MUSL)/src/locale/c_locale.c \
    $(addprefix $(MUSL)/src/exit/,atexit.c at_quick_exit.c quick_exit.c) \
    library/c/adapted/exit.c library/c/adapted/_Exit.c library/c/lock.c library/c/abort.c library/c/assert.c \
    library/c/pages.c library/c/malloc.c library/c/adapted/malloc.c \
    $(addprefix $(MUSL)/src/malloc/mallocng/,aligned_alloc.c free.c malloc_usable_size.c realloc.c) \
    $(addprefix $(MUSL)/src/malloc/,calloc.c free.c libc_calloc.c memalign.c posix_memalign.c realloc.c reallocarray.c \
        replaced.c) \
    $(addprefix $(MUSL)/src/stdlib/,abs.c atoi.c atol.c atoll.c bsearch.c div.c imaxabs.c imaxdiv.c labs.c ldiv.c \
        llabs.c lldiv.c qsort.c qsort_nr.c strtol.c) \
    $(MUSL)/src/internal/intscan.c $(MUSL)/src/internal/shgetc.c library/c/no-files.c \
    $(addprefix $(MUSL)/src/search/,hsearch.c insque.c lsearch.c tdelete.c tdestroy.c tfind.c tsearch.c twalk.c) \
    $(addprefix $(MUSL)/src/prng/,__rand48_step.c __seed48.c drand48.c lcong48.c lrand48.c mrand48.c rand.c rand_r.c \
        random.c seed48.c srand48.c) \
    $(addprefix $(MUSL)/src/multibyte/,btowc.c c16rtomb.c c32rtomb.c internal.c mblen.c mbrlen.c mbrtoc16.c mbrtoc32.c \
        mbrtowc.c mbsinit.c mbsnrtowcs.c mbsrtowcs.c mbstowcs.c mbtowc.c wcrtomb.c wcsnrtombs.c wcsrtombs.c \
        wcstombs.c wctob.c wctomb.c)

soundfiles.1_FILES := $(LIBRARY_SHARED) $(addprefix library/soundfiles/,source.c wavfile.c midifile.c mp3.c mod.c \
    xmfile.c xm-repair.c audiofile.c) $(LIBXM_FILES)
soundfiles.1_NEEDS := res2h.1

res2h.1_FILES_x86_64  := $(addprefix $(MUSL)/src/setjmp/x86_64/,setjmp.s longjmp.s)
res2h.1_FILES_aarch64 := $(addprefix $(MUSL)/src/setjmp/aarch64/,setjmp.s longjmp.s)

# For the Nano also what GCC calls for double and 64 bits. All of it, since other libraries and programs use it.
res2h.1_FILES_riscv32 := $(addprefix library/c/adapted/riscv32/,setjmp.S longjmp.S) \
    $(addprefix $(COMPILER_RT)/,adddf3.c subdf3.c muldf3.c divdf3.c negdf2.c comparedf2.c extendsfdf2.c truncdfsf2.c \
        fixdfsi.c fixdfdi.c fixunsdfsi.c fixunsdfdi.c floatsidf.c floatunsidf.c floatdidf.c floatundidf.c fixsfdi.c \
        fixunssfdi.c floatdisf.c floatundisf.c fp_mode.c muldi3.c ashldi3.c ashrdi3.c lshrdi3.c divdi3.c udivdi3.c \
        moddi3.c umoddi3.c divmoddi4.c udivmoddi4.c cmpdi2.c ucmpdi2.c negdi2.c clzsi2.c clzdi2.c ctzsi2.c ctzdi2.c \
        ffsdi2.c popcountsi2.c popcountdi2.c paritysi2.c paritydi2.c bswapsi2.c bswapdi2.c)

base2h.1_NEEDS := res2h.1
base2h.1_FILES := $(LIBRARY_SHARED) \
    $(addprefix library/base2h/,program.c entry.c folder.c link.c date.c events.c keyboard.c mouse.c settings.c log.c \
        own.c waiting.c signals.c process.c sound.c notes.c \
        address.c error-words.c network-entry.c connection.c server.c udp.c \
        clock.c power.c random.c wifi.c key-text.c changes.c bluetooth.c pairing.c bluetooth-entry.c \
        communication.c pty.c thread.c) \
    library/shared/folder-key.c kernel/utilities/utf8.c \
    $(addprefix $(MUSL)/src/env/,__environ.c getenv.c setenv.c putenv.c unsetenv.c clearenv.c)

# The FILE of C, on descriptors, which are numbers for the kernel's streams; printf, scanf and strtod, and the little of
# math.h and wchar.h that they need. intscan.c and shgetc.c are in res2h.1 too, where they never read a file.
core.1_NEEDS := base2h.1 res2h.1
core.1_FILES := $(LIBRARY_SHARED) library/shared/folder-key.c \
    $(addprefix library/c/,core.c errors.c descriptors.c names.c remove.c rename.c) \
    $(addprefix library/c/adapted/,__fdopen.c __lockfile.c __randname.c __stdio_close.c __stdio_exit.c \
        __stdio_read.c __stdio_seek.c __stdio_write.c __stdout_write.c flockfile.c fmemopen.c fopen.c freopen.c \
        ftrylockfile.c funlockfile.c ofl.c open_memstream.c stderr.c stdin.c stdout.c tempnam.c tmpfile.c tmpnam.c \
        floatscan.c strtod.c vfprintf.c vfscanf.c) \
    $(addprefix $(MUSL)/src/stdio/,__fmodeflags.c __overflow.c __toread.c __towrite.c __uflow.c asprintf.c clearerr.c \
        dprintf.c ext.c ext2.c fclose.c feof.c ferror.c fflush.c fgetc.c fgetln.c fgetpos.c fgets.c fileno.c \
        fopencookie.c fprintf.c fputc.c fputs.c fread.c fscanf.c fseek.c fsetpos.c ftell.c fwrite.c getc.c \
        getc_unlocked.c getchar.c getchar_unlocked.c getdelim.c getline.c gets.c getw.c ofl_add.c perror.c printf.c \
        putc.c putc_unlocked.c putchar.c putchar_unlocked.c puts.c putw.c rewind.c scanf.c setbuf.c setbuffer.c \
        setlinebuf.c setvbuf.c snprintf.c sprintf.c sscanf.c ungetc.c vasprintf.c vdprintf.c vprintf.c vscanf.c \
        vsnprintf.c vsprintf.c vsscanf.c) \
    $(addprefix $(MUSL)/src/stdlib/,atof.c ecvt.c fcvt.c gcvt.c) \
    $(addprefix $(MUSL)/src/internal/,intscan.c shgetc.c) \
    $(addprefix $(MUSL)/src/math/,copysign.c fabs.c fmod.c frexp.c scalbn.c) \
    $(addprefix $(MUSL)/src/string/,wcscmp.c wcscpy.c wcslen.c wcsncpy.c wcsnlen.c wmemchr.c wmemcpy.c \
        wmemset.c)

# For the Nano also what GCC calls to turn a long double into a double and back, for %Lf and strtold.
core.1_FILES_riscv32 := library/c/long-double.c
# What long-double.c exports: these files of Espressif's libgcc.a, whose own names can't leave a library.
LONG_DOUBLE := extenddftf2 trunctfdf2
