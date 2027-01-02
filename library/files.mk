# The libraries of /rom/lib, and the files that each is made of: NAME_FILES on both platforms, and
# NAME_FILES_<processor> only on that one. The Makefile includes it.
# How they are built: doc/internals/c-library.md.

# NAME_NEEDS: the other libraries that it calls, which come before it here.
LIBRARY_NAMES := res2h.1 base2h.1 core.1 math.1 rare-math.1 text.1 posix.1 soundfiles.1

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

# The terminal's core, which isn't a library of /rom/lib: it is built into each program that uses it. The same for
# libvterm, whose code isn't written for our warnings.
LIBVTERM_FILES    := $(addprefix third_party/libvterm/src/,encoding.c keyboard.c mouse.c parser.c pen.c screen.c state.c \
                         unicode.c vterm.c)
TERMINAL_FILES    := $(addprefix library/terminal/,terminal.c keys.c mouse.c colors.c resized.c history.c) \
                     kernel/utilities/utf8.c $(LIBVTERM_FILES)
TERMINAL_INCLUDES := -isystem third_party/libvterm/include -isystem third_party/libvterm/src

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
    $(addprefix library/base2h/,program.c entry.c folder.c details.c link.c date.c events.c keyboard.c mouse.c settings.c log.c \
        own.c waiting.c signals.c process.c sound.c notes.c \
        address.c error-words.c connection.c server.c udp.c \
        clock.c power.c random.c wifi.c key-text.c changes.c bluetooth.c pairing.c bluetooth-entry.c \
        communication.c pty.c thread.c) \
    library/shared/folder-key.c library/shared/network-entry.c kernel/utilities/utf8.c \
    $(addprefix $(MUSL)/src/env/,__environ.c getenv.c setenv.c putenv.c unsetenv.c clearenv.c)

# The FILE of C, on descriptors, which are numbers for the kernel's streams; printf, scanf and strtod, and the little of
# math.h and wchar.h that they need; time, the one locale, and the marks of float.
# intscan.c and shgetc.c are in res2h.1 too, where they never read a file.
core.1_NEEDS := base2h.1 res2h.1
core.1_FILES := $(LIBRARY_SHARED) library/shared/folder-key.c \
    $(addprefix library/c/,core.c errors.c descriptors.c names.c remove.c rename.c clock.c locale.c entropy.c) \
    $(addprefix library/c/adapted/,__fdopen.c __lockfile.c __randname.c __stdio_close.c __stdio_exit.c \
        __stdio_read.c __stdio_seek.c __stdio_write.c __stdout_write.c flockfile.c fmemopen.c fopen.c freopen.c \
        ftrylockfile.c funlockfile.c ofl.c open_memstream.c stderr.c stdin.c stdout.c tempnam.c tmpfile.c tmpnam.c \
        floatscan.c strtod.c vfprintf.c vfscanf.c __tz.c) \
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
        wmemset.c) \
    $(addprefix $(MUSL)/src/time/,__month_to_secs.c __secs_to_tm.c __tm_to_secs.c __year_to_secs.c asctime.c \
        asctime_r.c ctime.c ctime_r.c difftime.c gmtime.c gmtime_r.c localtime.c localtime_r.c mktime.c strftime.c \
        strptime.c timegm.c) \
    $(addprefix $(MUSL)/src/locale/,langinfo.c localeconv.c strcoll.c strxfrm.c strtod_l.c) \
    $(addprefix $(MUSL)/src/fenv/,__flt_rounds.c fegetexceptflag.c feholdexcept.c fesetexceptflag.c fesetround.c \
        feupdateenv.c)

# POSIX, for ported programs. library/posix/names.txt has what it exports. Its fnmatch.c is hidden, for glob: text.1 has
# the one for programs.
posix.1_NEEDS := core.1 base2h.1 res2h.1
posix.1_FILES := $(LIBRARY_SHARED) library/shared/folder-key.c library/shared/network-entry.c \
    $(addprefix library/base2h/,entry.c details.c date.c) \
    $(addprefix library/posix/,begin.c path.c descriptor.c pipe.c named-pipe.c own.c stat.c folder.c listing.c link.c \
        at.c date.c owner.c space.c pattern-classes.c users.c system.c limits.c log.c \
        start.c inherit.c script.c children.c foreground.c group.c wait.c spawn.c exec.c vfork.c shell.c \
        signal.c kill.c signal-wait.c terminal.c poll.c timer.c \
        thread-wait.c thread.c thread-attributes.c thread-keys.c mutex.c condition.c \
        read-write-lock.c barrier.c semaphore.c named-semaphore.c cancel.c thread-signal.c schedule.c c11-threads.c \
        socket.c socket-tcp.c socket-udp.c socket-local.c socket-move.c socket-options.c socket-address.c \
        network-names.c network-tables.c interfaces.c) \
    $(addprefix $(MUSL)/src/signal/,sigemptyset.c sigfillset.c sigaddset.c sigdelset.c sigismember.c sigisemptyset.c \
        sigorset.c sigandset.c sigrtmin.c sigrtmax.c siginterrupt.c) \
    $(addprefix $(MUSL)/src/misc/,getopt.c getopt_long.c getsubopt.c basename.c dirname.c get_current_dir_name.c) \
    $(addprefix $(MUSL)/src/dirent/,scandir.c alphasort.c versionsort.c) \
    $(addprefix $(MUSL)/src/regex/,glob.c fnmatch.c) library/c/adapted/nftw.c \
    $(addprefix $(MUSL)/src/temp/,mkdtemp.c mkostemp.c mkostemps.c mkstemp.c mkstemps.c mktemp.c) \
    $(addprefix $(MUSL)/src/unistd/,ctermid.c sleep.c usleep.c) \
    $(addprefix $(MUSL)/src/network/,inet_addr.c inet_aton.c inet_legacy.c inet_ntoa.c inet_ntop.c inet_pton.c htons.c \
        htonl.c ntohs.c ntohl.c in6addr_any.c in6addr_loopback.c gai_strerror.c herror.c hstrerror.c ent.c netname.c \
        gethostbyname.c gethostbyname2.c gethostbyname_r.c gethostbyaddr.c gethostbyaddr_r.c getservbyname.c \
        getservbyport.c getservbyport_r.c if_freenameindex.c) \
    $(addprefix $(MUSL)/src/termios/,cfgetospeed.c cfmakeraw.c cfsetospeed.c) \
    $(addprefix $(MUSL)/src/,legacy/err.c legacy/ftw.c legacy/futimes.c legacy/lutimes.c legacy/utmpx.c linux/utimes.c stat/futimesat.c time/utime.c \
        internal/syscall_ret.c)
posix.1_FILES_riscv32 := library/posix/vfork-riscv32.S $(MUSL)/src/signal/riscv32/sigsetjmp.s
posix.1_FILES_x86_64  := library/posix/vfork-x86_64.S $(MUSL)/src/signal/x86_64/sigsetjmp.s
posix.1_FILES_aarch64 := library/posix/vfork-aarch64.S $(MUSL)/src/signal/aarch64/sigsetjmp.s

# For the Nano also what GCC calls to turn a long double into a double and back, for %Lf and strtold.
core.1_FILES_riscv32 := library/c/long-double.c $(MUSL)/src/fenv/riscv32/fenv.S
# What long-double.c exports: these files of Espressif's libgcc.a, whose own names can't leave a library.
LONG_DOUBLE := extenddftf2 trunctfdf2
# The marks and the rounding of the processor (fenv.h), which math.1 and rare-math.1 look at.
core.1_FILES_x86_64  := $(MUSL)/src/fenv/x86_64/fenv.s
core.1_FILES_aarch64 := $(MUSL)/src/fenv/aarch64/fenv.s

# math.h for float and double, but for what core.1 has of it, and what has to do with long double (names that end in l,
# and nexttoward). Each processor has some in one instruction, which take the place of musl's general ones.
math.1_NEEDS := core.1 res2h.1
math.1_FILES := $(LIBRARY_SHARED)
MATH := __cos.c __cosdf.c __expo2.c __expo2f.c __fpclassify.c __fpclassifyf.c __math_divzero.c \
        __math_divzerof.c __math_invalid.c __math_invalidf.c __math_oflow.c __math_oflowf.c __math_uflow.c \
        __math_uflowf.c __math_xflow.c __math_xflowf.c __rem_pio2.c __rem_pio2_large.c __rem_pio2f.c \
        __signbit.c __signbitf.c __sin.c __sindf.c __tan.c __tandf.c acos.c acosf.c acosh.c acoshf.c asin.c \
        asinf.c asinh.c asinhf.c atan.c atan2.c atan2f.c atanf.c atanh.c atanhf.c cbrt.c cbrtf.c ceil.c \
        ceilf.c copysignf.c cos.c cosf.c cosh.c coshf.c erf.c erff.c exp.c exp10.c exp10f.c exp2.c exp2f.c \
        exp2f_data.c exp_data.c expf.c expm1.c expm1f.c fabsf.c fdim.c fdimf.c finite.c finitef.c floor.c \
        floorf.c fma.c fmaf.c fmax.c fmaxf.c fmin.c fminf.c fmodf.c frexpf.c hypot.c hypotf.c ilogb.c ilogbf.c \
        j0.c j0f.c j1.c j1f.c jn.c jnf.c ldexp.c ldexpf.c lgamma.c lgamma_r.c lgammaf.c lgammaf_r.c llrint.c \
        llrintf.c llround.c llroundf.c log.c log10.c log10f.c log1p.c log1pf.c log2.c log2_data.c log2f.c \
        log2f_data.c log_data.c logb.c logbf.c logf.c logf_data.c lrint.c lrintf.c lround.c lroundf.c modf.c \
        modff.c nan.c nanf.c nearbyint.c nearbyintf.c nextafter.c nextafterf.c pow.c pow_data.c powf.c \
        powf_data.c remainder.c remainderf.c remquo.c remquof.c rint.c rintf.c round.c roundf.c scalb.c \
        scalbf.c scalbln.c scalblnf.c scalbnf.c signgam.c significand.c significandf.c sin.c sincos.c \
        sincosf.c sinf.c sinh.c sinhf.c sqrt.c sqrt_data.c sqrtf.c tan.c tanf.c tanh.c tanhf.c tgamma.c \
        tgammaf.c trunc.c truncf.c
# $(call math-files,PROCESSOR,NAMES,ALL): the files ALL, but these from the processor's folder, as C or as assembly.
math-files = $(addprefix $(MUSL)/src/math/$(1)/,$(2)) $(addprefix $(MUSL)/src/math/,$(filter-out $(2:.s=.c),$(3)))
math.1_FILES_riscv32 := $(call math-files,riscv32,copysignf.c fabsf.c fmaf.c fmaxf.c fminf.c sqrtf.c,$(MATH))
math.1_FILES_x86_64  := $(call math-files,x86_64,fabsf.c llrint.c llrintf.c lrint.c lrintf.c sqrt.c sqrtf.c,$(MATH))
math.1_FILES_aarch64 := $(call math-files,aarch64,ceil.c ceilf.c fabsf.c floor.c floorf.c \
        fma.c fmaf.c fmax.c fmaxf.c fmin.c fminf.c llrint.c llrintf.c llround.c llroundf.c lrint.c lrintf.c \
        lround.c lroundf.c nearbyint.c nearbyintf.c rint.c rintf.c round.c roundf.c sqrt.c sqrtf.c trunc.c \
        truncf.c,$(MATH))

# What has to do with long double in math.h, and complex.h. Nothing else needs them, so most programs don't load them.
rare-math.1_NEEDS := math.1 core.1 res2h.1
rare-math.1_FILES := $(LIBRARY_SHARED) library/c/adapted/catanl.c \
    $(addprefix $(MUSL)/src/complex/,__cexp.c __cexpf.c cabs.c cabsf.c cabsl.c cacos.c cacosf.c cacosh.c \
        cacoshf.c cacoshl.c cacosl.c carg.c cargf.c cargl.c casin.c casinf.c casinh.c casinhf.c casinhl.c \
        casinl.c catan.c catanf.c catanh.c catanhf.c catanhl.c ccos.c ccosf.c ccosh.c ccoshf.c ccoshl.c \
        ccosl.c cexp.c cexpf.c cexpl.c cimag.c cimagf.c cimagl.c clog.c clogf.c clogl.c conj.c conjf.c conjl.c \
        cpow.c cpowf.c cpowl.c cproj.c cprojf.c cprojl.c creal.c crealf.c creall.c csin.c csinf.c csinh.c \
        csinhf.c csinhl.c csinl.c csqrt.c csqrtf.c csqrtl.c ctan.c ctanf.c ctanh.c ctanhf.c ctanhl.c ctanl.c)
RARE_MATH := __cosl.c __fpclassifyl.c __invtrigl.c __math_invalidl.c __polevll.c __rem_pio2l.c __signbitl.c \
        __sinl.c __tanl.c acoshl.c acosl.c asinhl.c asinl.c atan2l.c atanhl.c atanl.c cbrtl.c ceill.c \
        copysignl.c coshl.c cosl.c erfl.c exp10l.c exp2l.c expl.c expm1l.c fabsl.c fdiml.c floorl.c fmal.c \
        fmaxl.c fminl.c fmodl.c frexpl.c hypotl.c ilogbl.c ldexpl.c lgammal.c llrintl.c llroundl.c log10l.c \
        log1pl.c log2l.c logbl.c logl.c lrintl.c lroundl.c modfl.c nanl.c nearbyintl.c nextafterl.c nexttoward.c \
        nexttowardf.c nexttowardl.c powl.c remainderl.c remquol.c rintl.c roundl.c scalblnl.c scalbnl.c \
        sincosl.c sinhl.c sinl.c sqrtl.c tanhl.c tanl.c tgammal.c truncl.c
rare-math.1_FILES_x86_64  := $(call math-files,x86_64,__invtrigl.s acosl.s asinl.s atan2l.s atanl.s ceill.s \
        exp2l.s expl.s expm1l.s fabsl.c floorl.s fmodl.c llrintl.c log10l.s log1pl.s log2l.s logl.s lrintl.c \
        remainderl.c remquol.c rintl.c sqrtl.c truncl.s,$(RARE_MATH))
rare-math.1_FILES_aarch64 := $(call math-files,aarch64,,$(RARE_MATH))
# For the Nano also what GCC calls to calculate with long double, which has 128 bits there, and with complex numbers.
rare-math.1_FILES_riscv32 := $(call math-files,riscv32,,$(RARE_MATH)) \
    $(addprefix library/c/,long-double-arithmetic.c divide-long-double.c complex-long-double.c) \
    $(addprefix $(COMPILER_RT)/,muldc3.c divdc3.c mulsc3.c divsc3.c)
# What long-double-arithmetic.c exports, from libgcc.a. Its division, divtf3, can't be in a shared library.
LONG_DOUBLE_ARITHMETIC := addtf3 subtf3 multf3 eqtf2 getf2 letf2 unordtf2 extendsftf2 trunctfsf2 fixtfsi fixunstfsi \
    fixtfdi fixunstfdi floatsitf floatunsitf floatditf floatunditf

# Regular expressions, wide characters and iconv.
text.1_NEEDS := core.1 res2h.1
text.1_FILES := $(LIBRARY_SHARED) library/c/iconv-tables.c \
    $(addprefix library/c/adapted/,iconv.c open_wmemstream.c wcstod.c) \
    $(addprefix $(MUSL)/src/regex/,fnmatch.c regcomp.c regerror.c regexec.c tre-mem.c) \
    $(addprefix $(MUSL)/src/locale/,iconv_close.c wcscoll.c wcsxfrm.c) \
    $(addprefix $(MUSL)/src/stdio/,fgetwc.c fgetws.c fputwc.c fputws.c fwide.c fwprintf.c fwscanf.c getwc.c \
        getwchar.c putwc.c putwchar.c swprintf.c swscanf.c ungetwc.c vfwprintf.c vfwscanf.c vswprintf.c vswscanf.c \
        vwprintf.c vwscanf.c wprintf.c wscanf.c) \
    $(addprefix $(MUSL)/src/string/,wcpcpy.c wcpncpy.c wcscasecmp.c wcscasecmp_l.c wcscat.c wcschr.c wcscspn.c \
        wcsdup.c wcsncasecmp.c wcsncasecmp_l.c wcsncat.c wcsncmp.c wcspbrk.c wcsrchr.c wcsspn.c wcsstr.c wcstok.c \
        wcswcs.c wmemcmp.c wmemmove.c) \
    $(addprefix $(MUSL)/src/ctype/,iswalnum.c iswalpha.c iswblank.c iswcntrl.c iswctype.c iswdigit.c iswgraph.c \
        iswlower.c iswprint.c iswpunct.c iswspace.c iswupper.c iswxdigit.c towctrans.c wcswidth.c wctrans.c \
        wcwidth.c) \
    $(MUSL)/src/stdlib/wcstol.c $(MUSL)/src/time/wcsftime.c
# The files of /rom/lib/iconv, which text.1 maps when it needs them (library/c/iconv-tables.h).
ICONV_TABLES := jis0208 revjis gb18030 big5 hkscs ksc
