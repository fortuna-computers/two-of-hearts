# C library

The standard C library for programs, in [shared libraries](platform.md#libraries) that the system has in `/rom/lib`. It
is [musl](https://musl.libc.org) 1.2.5: its headers and its functions, with a few changed to use our kernel. It is
being built in parts: this page says what is there, and [what is in the POSIX library](#what-is-in-the-posix-library).

- [The libraries](#the-libraries)
- [What is in the POSIX library](#what-is-in-the-posix-library)
- [What differs from standard C](#what-differs-from-standard-c)
- [Memory](#memory)
- [Files](#files)
- [Formats and decimals](#formats-and-decimals)
- [Mathematics](#mathematics)
- [Regular expressions](#regular-expressions)
- [Wide characters](#wide-characters)
- [Character sets](#character-sets)
- [Time](#time)
- [Locale](#locale)
- [Random bytes and rounding](#random-bytes-and-rounding)
- [`long double` and complex numbers](#long-double-and-complex-numbers)
- [When the program is wrong](#when-the-program-is-wrong)
- [Descriptors](#descriptors)
- [Errors](#errors)
- [Threads](#threads)
- [Where the arithmetic comes from](#where-the-arithmetic-comes-from)
- [A program that uses it](#a-program-that-uses-it)
- [How a program starts and ends](#how-a-program-starts-and-ends)
- [The files](#the-files)
- [Building](#building)
- [Adding a function](#adding-a-function)
- [A newer musl](#a-newer-musl)
- [Tests](#tests)

## The libraries

| Library | Needs | |
|---|---|---|
| `res2h.1` | | strings, memory and calculations, below, and [our own functions](../developer/res2h.md) |
| `base2h.1` | `res2h.1` | [our own functions](../developer/b2h-folder.md), and the variables of `getenv` |
| `core.1` | both | [files](#files), with `stdio.h`, [`printf`, `scanf` and `strtod`](#formats-and-decimals), [time](#time) and the [locale](#locale) |
| `math.1` | `core.1`, `res2h.1` | [`math.h`](#mathematics), for `float` and `double` |
| `rare-math.1` | `math.1`, `core.1`, `res2h.1` | [`long double` and `complex.h`](#long-double-and-complex-numbers) |
| `text.1` | `core.1`, `res2h.1` | [regular expressions](#regular-expressions), [wide characters](#wide-characters) and [`iconv`](#character-sets) |
| `posix.1` | `core.1`, `base2h.1`, `res2h.1` | [POSIX](posix.md), for ported programs |
| `soundfiles.1` | `res2h.1` | [sound files](../developer/soundfiles.md) |

`base2h.1` has [our own functions](../developer/b2h-folder.md) `b2h_`, and
musl's `getenv`, `setenv`, `putenv`, `unsetenv`, `clearenv` and `environ` (`src/env`), which
[see the same variables](../developer/b2h-program.md#the-variables) as `b2h_program_env`. Besides
[our own functions](../developer/res2h.md), `res2h_`, `res2h.1` has:

| Header | |
|---|---|
| `string.h`, `strings.h` | All; `strcoll` and `strxfrm` are in `core.1` |
| `ctype.h` | All but the functions that end in `_l` of other locales: there is only one |
| `errno.h` | `errno`, and `strerror`, `strerror_r` and `strsignal` of `string.h` |
| `stdlib.h` | Ending, whole numbers from text (`strtol`, `atoi`), `abs`, `div`, `qsort`, `bsearch`, `rand`, `random`, `drand48`, UTF-8 (`mbtowc`, `wcstombs`) and [`malloc`](#memory), each with its companions, and `abort`. In `core.1`, decimals from text: `strtod`, `strtof`, `strtold`, `atof`, and the old `ecvt`, `fcvt` and `gcvt`. `getenv` and its companions are in `base2h.1` |
| `assert.h` | [All](#when-the-program-is-wrong) |
| `inttypes.h` | All; `wcstoimax` and `wcstoumax` are in `text.1` |
| `malloc.h` | `memalign` and `malloc_usable_size`, besides what `stdlib.h` has |
| `search.h` | All |
| `wchar.h`, `uchar.h` | What turns UTF-8 into characters and back: `mbrtowc`, `wcrtomb`, `mbsrtowcs`, `btowc`, `mbrtoc16` and the like. In `core.1`, what it needs itself: `wcslen`, `wcsnlen`, `wcscmp`, `wcscpy`, `wcsncpy`, `wmemchr`, `wmemcpy` and `wmemset`. In `text.1`, [all the rest](#wide-characters) |
| `wctype.h` | In `text.1`, [all](#wide-characters) |
| `regex.h`, `fnmatch.h` | In `text.1`, [all](#regular-expressions). `glob` is in [`posix.1`](posix.md#finding-and-making-names); `wordexp` isn't there yet |
| `iconv.h` | In `text.1`, [all](#character-sets) |
| `math.h` | In `math.1`, [all for `float` and `double`](#mathematics), but for the five that `core.1` needs itself and has: `frexp`, `scalbn`, `fmod`, `copysign` and `fabs`. What takes or gives a `long double`, and `nexttoward`, is in `rare-math.1`, [all](#long-double-and-complex-numbers) |
| `complex.h` | In `rare-math.1`, [all](#long-double-and-complex-numbers) |
| `stdio.h` | In `core.1`, all but `popen`, `pclose`, `renameat`, `ctermid` and `cuserid` |
| `stdio_ext.h` | In `core.1`, all |
| `time.h`, `sys/time.h` | In `core.1`, [all but](#time) `timer_create` and its companions, `getdate` and `clock_getcpuclockid`; of `sys/time.h` only `gettimeofday` |
| `locale.h`, `langinfo.h` | In `core.1`, [all](#locale) |
| `fenv.h` | In `core.1`, [all](#random-bytes-and-rounding) |
| `sys/random.h`, `unistd.h` | In `core.1`, only `getrandom` and `getentropy` |
| `setjmp.h` | `setjmp`, `_setjmp`, `longjmp` and `_longjmp`, not `sigsetjmp` |

All of musl's headers are there, so a program that calls anything else compiles, and the linker then says which function
is missing.

It takes 56 KB of a program's memory on the Nano, where its file has 70 KB, all with our own functions.
`core.1` takes 59 KB, and its file has 72 KB. `math.1` takes 88 KB, and its file has 98 KB. `rare-math.1` takes 105 KB, and its file has 113 KB.
`text.1` takes 65 KB, and its file has 74 KB, without [its tables](#the-tables). Each running program has its own copy.

## What is in the POSIX library

Of standard C, `signal`, `raise`, `system` and all of `threads.h` are in [`posix.1`](posix.md). `test/pc/c17-functions.txt` has each of them by
name. `stdatomic.h` isn't among musl's headers: it is the compiler's own.

## What differs from standard C

- **Text is always UTF-8.** `MB_CUR_MAX` is 4. The messages are in English. What isn't UTF-8, such as half a
  surrogate or a character written with more bytes than it needs, is an error, `EILSEQ`.
- **`rand` and `drand48` have no locks**: two threads must not call them at the same time.
- **`strtol` and its companions set `errno` to `EINVAL`** when the text has no number, which C leaves open.
- **`at_quick_exit` takes 32 functions**, and refuses the next ones, as in musl. `atexit` takes as many
  as there is memory for.
- **What a file asks to be called at its start or end isn't called**: GCC's `constructor` and `destructor`.

## Memory

`malloc` is musl's newer one, `mallocng`, on top of [`memory_more`](process.md#more-memory):

| | |
|---|---|
| `malloc`, `free`, `realloc`, ... | musl's. Blocks up to 128 KB share pages with others of about the same size |
| `library/c/pages.c` | Ours: whole pages of 4 KB, for groups of blocks, and for each block over 128 KB |
| `memory_more` | The kernel's call: pieces of 64 KB, 128 KB and so on |

- **What is freed stays with the program**, for its next `malloc`: the kernel never takes a piece back. So `memory` in
  [`/proc/12/info`](process.md#in-proc) never goes down.
- Pages are taken from the smallest free stretch where they fit, so that the large ones stay whole. Those that are side by
  side are joined, also when two pieces of the kernel are.
- Without memory it gives NULL, and `errno` is `ENOMEM`. On the Nano, with [memory
  protection](nano.md#memory-protection), that may be because the program has its 8 areas, though there is memory: a
  program that only asks for blocks of 64 KB got 10.5 MB.
- A large block needs a piece that is larger than it, so for the first 3 MB the program gets all the pieces up to 4 MB.
- **A mistake stops the program.** When a block is freed twice, or at an address in its middle, or something was written
  just after its end, `free` and `realloc` notice, in most cases, and the program crashes there. The log has only the
  innermost function, which is inside `free`:

```
program: ERROR: c-memory (3) crashed: write to 0x0, in a_crash, atomic.h:250 of res2h.1
```

On the Nano `malloc` with `free` takes about 6 us for 16 bytes, 2 us for 1 KB, and 170 us for 100 KB, most of it to fill
it with zeros.

## Files

`fopen` and the rest of `stdio.h` are musl's `FILE`, on [descriptors](#descriptors) of our own. They are for ported
programs. Ours use [`res2h`](../developer/res2h.md) and [`base2h`](../developer/b2h-folder.md).

- **Paths** may be short: they begin at the [current folder](../developer/b2h-program.md#the-current-folder).
- **When it is written.** A buffer has 1 KB. In a file it is written when it is full; anywhere else, such as a pipe,
  also at the end of each line; `stderr` at once. `setvbuf` changes that. The first line that `stdout` writes in a
  file goes at once.
- **`fopen` of a folder** is `EISDIR`, also only to read.
- **`freopen` without a name** takes only a way of opening that the file already allows; any other is `EBADF`.
- **`remove`** takes a file, a link itself or an empty folder, also with the mark `read_only`, which POSIX allows.
- **`rename`** happens whole or not at all, also onto a file that is there, marked or open. Two paths of the same file
  change nothing: so on a card, `rename` can't change only the capitals of a name. Between two devices it is
  `EXDEV`: copy and remove, or use [`res2h_move`](../developer/res2h.md#res2h_move-res2h_copy).
- **`tmpfile`** is in `/tmp`, and has no name.

### With `base2h`

`stdin`, `stdout` and `stderr` are the streams of `b2h_program_input`, `_output` and `_error`, so what both write goes
to one place. What waits in the buffer of `stdout` isn't there yet: call `fflush` before writing with `res2h`.
`fclose(stdout)` and `freopen` really close that stream, so who reads the other end of a pipe sees its end, and then
writing in `b2h_program_output` is an error.

### Locks

Each `FILE` has a lock, which every function of `stdio.h` takes, but for `getc_unlocked`, `putc_unlocked`,
`getchar_unlocked` and `putchar_unlocked`. So lines of several threads written with `fputs` don't mix, and `flockfile`
keeps several calls together. In musl the locks only count from the first thread on, which our library can't see. A
thread that ends with a lock keeps it.

### When the program ends

`exit`, and returning from `main`, write what is left in the buffers, after the functions of `atexit`. A `FILE` that another
thread is using, such as one that waits in `fgets(stdin)`, is tried for 100 ms, and then what its buffer has is lost:
otherwise the program would never end. A crash, a "stop" and `_Exit` write nothing that is left.

## Formats and decimals

`printf`, `scanf`, `perror` and their companions are musl's, in `core.1`, and can be used by our own programs too.

- `%ls`, `%lc` and `%S` write wide characters as UTF-8, and `%m` is `strerror(errno)`.
- A whole `printf` has the lock of its `FILE`, so what several threads write doesn't mix.
- **All is calculated in `double`**, where musl uses `long double`, which the Nano would have to do in software. So
  `%Lf` turns its number into a `double` first, and `strtold` and `scanf("%Lf")` give what fits in a `double`.
- **Each number is rounded once**, to the nearest: `printf` writes as many right digits as it is asked for, and what
  `%.17g` or `%a` writes, `strtod` reads back to the last bit. `strtof` isn't a `strtod` that is rounded again.
- Too large is infinity, and too small is 0, both with `ERANGE`. For a number that is so small that it loses
  digits, but isn't 0, `ERANGE` doesn't always come: C leaves that open.
- After a field that doesn't match, `scanf` gives back one character only: from `1.5e x`, `%lf` takes `1.5e` and gives nothing.

On the Nano `printf` of one line to `/dev/null` takes 63 us with a whole number, and 77 us with a decimal, each with its own
write, since it isn't a file. It takes 1.1 KB of stack; a further thread has 64 KB.

## Mathematics

`math.1` has musl's `math.h`. A program names it, and `core.1` after it, [as the others](#a-program-that-uses-it).

- **Prefer `float` on the Nano**, with the functions that end in `f`, such as `sinf`: its processor has no `double`. With
  `double` even adding is a call. What each takes there, in microseconds:

| | `float` | `double` |
|---|---|---|
| `sqrt` | 0.05 | 0.8 |
| `sin` | 7 | 13 |
| `pow` | 13 | 33 |

- `sinf`, `powf` and others of `float` are not much faster, since musl calculates them inside with `double`. In a game,
  a table of sines made at the start is faster. `sqrtf`, `fabsf`, `fmaf`, `fminf`, `fmaxf` and `copysignf` are one instruction each.
- **How exact it is.** `sqrt`, `fma`, `fmod`, `remainder`, and those that round, such as `floor`, give the nearest number
  there is. The others, in the tests, are at most 2 units of the last place away with `double` and 1 with `float`; `tgamma`,
  `lgamma`, `erf` and Bessel's (`j0`, `y0`) at most 4.
- **`errno` isn't set**, as always in musl: `sqrt(-1)` is NaN and `log(0)` is minus infinity.
- `lgamma` writes its sign in `signgam`, which all threads share: with several, use `lgamma_r`.

## Regular expressions

`regcomp` and `regexec`, basic and extended, and `fnmatch` are musl's, in `text.1`. A program names it before `core.1`,
[as the others](#a-program-that-uses-it). A character is one of UTF-8, not a byte, also in `.` and `[à-ü]`.

- **The match** is the longest of those that begin first. With repetitions inside of each other, the text of each group may
  differ from what glibc gives: of `((a)|(b))*` in `ab`, group 2 is nothing, and in glibc the `a` of the round before. In
  one tested case it isn't what POSIX says either: of `(a*)(ab)*(b*)` in `abb`, group 1 is empty.
- `[[.a.]]` and `[[=a=]]` are `REG_ECOLLATE`. `a{1,256}` is `REG_BADBR`: 255 is the most.
- **An expression can ask for a lot of memory**: `(a{255}){255}` has 65,025 steps. Without it, or with a text of more than
  1,023,999 bytes, `regcomp` gives `REG_ESPACE`.

On the Nano `regcomp` of `[a-c]+(d|e)*[0-9]{2,3}$` takes 0.5 ms, and `regexec` 0.6 us for each byte that it looks at.

## Wide characters

A `wchar_t` has 32 bits, one Unicode character. `text.1` has what `wchar.h` and `wctype.h` have beside `core.1`: texts,
`wcstol` and `wcstod`, `wprintf` and `wscanf`, `fgetws` and the like, `open_wmemstream`, `wcsftime`, and `towupper`, `iswalpha`
and `wcwidth` for all of Unicode.

- A file is always UTF-8. What isn't is `EILSEQ`, and the function gives `WEOF`.
- **The first function that reads or writes a `FILE` decides** whether it is for characters or bytes (`fwide`). Mixing them
  isn't refused.
- Decimals are `double`, [as in `printf`](#formats-and-decimals).

## Character sets

`iconv`, in `text.1`, turns a text of one character set into another.

| | Names |
|---|---|
| Unicode | `UTF-8`, `UTF-16`, `UTF-32`, `UCS-2` and `UCS-4`, those with `LE` or `BE` too, and `WCHAR_T` |
| One byte each | `ASCII`, `ISO-8859-1` to `16` (but 12), `windows-1250` to `1258`, `KOI8-R`, `KOI8-U`, `CP437`, `CP850`, `CP866`, `TIS-620`, `IBM1047` |
| Japanese | `EUC-JP`, `Shift_JIS`, `ISO-2022-JP` |
| Chinese, only from it | `GB18030`, `GBK`, `GB2312`, `Big5`, `Big5-HKSCS` |
| Korean, only from it | `EUC-KR`, `CP949` |

- Capitals, `-` and `_` in the names don't count. Any other name is `EINVAL`, and so is what it only reads, as the target.
- **What the target lacks becomes `*`**, and `iconv` returns how many there were. `//TRANSLIT` isn't known.
- `UTF-16` and `UTF-32` are read by the mark at their start, or else as `BE`. They are written as `BE`, without a mark.
- In `Shift_JIS` and `EUC-JP` the wide backslash becomes the plain one. Everything else is what Python gives, but for some
  symbols of Big5 and of GB2312.

On the Nano 1,000 bytes to UTF-8 take 0.3 to 0.4 ms, and the first time up to 8 ms, with the table to load. A Korean syllable
beyond the 2,350 of KS X 1001 takes much longer, since `iconv` goes through its table up to 16 times for each.

### The tables

Those of Chinese, Japanese and Korean are files in `/rom/lib/iconv`, so that the programs that don't need them don't have
them in memory, and those that do share one copy.

| File | For | KB | In memory |
|---|---|---|---|
| `jis0208` | the three of Japanese | 16 | 32 |
| `revjis` | Japanese as the target, besides `jis0208` | 14 | 32 |
| `gb18030` | `GB18030`, `GBK`, `GB2312` | 47 | 64 |
| `big5` | `Big5`, `Big5-HKSCS` | 28 | 32 |
| `hkscs` | the same two: both need it | 11 | 16 |
| `ksc` | `EUC-KR`, `CP949` | 18 | 32 |

- `iconv_open` [maps](block.md#mapping) the file when a program first asks for such a set, and it stays until the program
  ends. On the Nano each takes one of the program's [8 areas](nano.md#memory-protection), and a power of two in memory.
- A file that isn't in `/rom/lib/iconv`, or has another size, is looked for in `/sd/lib/iconv`. Without it `iconv_open` is
  `EINVAL`, as for a set that it doesn't know; without memory or areas, `ENOMEM`.
- **Each has the numbers of 16 bits as they are in memory.** `scripts/make-iconv-tables.c` writes them from musl's headers when
  the system is built, and `library/c/iconv-tables.h` has their sizes.

## Time

`library/c/clock.c` has the clocks, on [`base2h`'s](../developer/b2h-clock.md), which keeps `/dev/clock` open. The calendar is musl's.

| Clock | | Step |
|---|---|---|
| `CLOCK_REALTIME` | the date, in UTC. `time`, `gettimeofday` and `timespec_get` read it too | 1 us |
| `CLOCK_MONOTONIC` | since the computer started. Setting the date doesn't change it | 1 us |
| `CLOCK_PROCESS_CPUTIME_ID` | the processor time of the program, from [`/proc`](process.md#in-proc). `clock` reads it too, and gives -1 if it is unknown, or over 35 minutes on the Nano | 1 ms |
| `CLOCK_THREAD_CPUTIME_ID`, or one of `pthread_getcpuclockid` | the same of a thread | 1 ms |

- Any other clock is `EINVAL`.
- **`clock_settime`** sets the computer's date, from 1970 to 9999.
- **`nanosleep`** sleeps whole milliseconds, rounded up. A function of
  [`process_on_signal`](process.md#being-interrupted) ends it early, with `EINTR` and the time left.
- **`clock_nanosleep` until a date** (`TIMER_ABSTIME` with `CLOCK_REALTIME`) notices within a second that the date was set.

On the Nano `clock_gettime` takes 75 to 90 us, and 1.4 ms for the processor time, so `clock` isn't for a loop.

### The zone

`localtime`, `mktime`, `strftime` and the like use, in this order:

1. **`TZ`**, in POSIX's form: `BRT3`, `<-03>3`, or with summer time `CET-1CEST,M3.5.0,M10.5.0/3`. Summer time without its
   dates has those of the United States. An empty `TZ`, or a name such as `America/Sao_Paulo`, is UTC, since there
   are no files of zones.
2. **The computer's [setting](system.md#the-time-zone)**, such as `-03:00`, which is then also the zone's name, in `%Z`. The
   program reads it once, at the first use: a change counts for the programs that start later. What the kernel refuses is UTC.

## Locale

There is one, `C.UTF-8`: text in UTF-8, English names, and a point in decimals. `"C"`, `"POSIX"` and `""` are other names of it. For
any other, `setlocale` and `newlocale` give NULL. `strcoll` compares as `strcmp`. `uselocale` always gives that one, and never
`LC_GLOBAL_LOCALE`.

## Random bytes and rounding

- `getrandom` and `getentropy` read [`/dev/random`](system.md#devrandom), and never wait.
- `fenv.h` is of the processor: on the Nano only `float` leaves marks, such as `FE_INEXACT`, and follows `fesetround`. `double` is
  made in software: it leaves no marks and always rounds to the nearest. In the emulator `double` does both.

## `long double` and complex numbers

`rare-math.1` has the functions of `math.h` for `long double`, which end in `l`, with `nexttoward`, and all of
`complex.h`. A program names it before `math.1`. It takes about 105 KB of each program that uses it on the Nano, besides
the 88 of `math.1`.

- **A program that calculates with `long double` needs it on the Nano**, even for `a + b`: GCC calls a function for it.
  The same goes for multiplying and dividing complex numbers of any kind. Without the library the linker says that
  `__addtf3`, `__muldc3` or the like is missing.
- **`long double` isn't the same everywhere**: 128 bits with 34 digits on the Nano and on AArch64, 80 bits with 19 digits
  in the emulator on x86-64.
- **How exact it is.** Adding, subtracting, multiplying, dividing, `fmal`, `fmodl`, `remainderl` and those that round
  give the nearest number there is. For the others, as part of the result:

| | 128 bits | 80 bits |
|---|---|---|
| `sqrtl`, `cbrtl`, `hypotl`, `sinl`, `cosl`, `tanl`, `asinl`, `acosl`, `atanl`, `atan2l`, `exp2l`, `exp10l` up to 16 | 1e-30 | 1e-17 |
| `expl`, `expm1l`, `logl`, `log2l`, `log10l`, `log1pl`, `powl`, `sinhl`, `coshl`, `tanhl`, `asinhl`, `acoshl`, `atanhl`, `erfl`, `erfcl`, `tgammal`, `lgammal`, other `exp10l` | **1e-15, as `double`** | 1e-17 |
| `cexpl`, `csqrtl`, `csinhl`, `ccoshl`, `ctanhl`, and `csinl`, `ccosl`, `ctanl` | 1e-14, as `double` | 1e-14, as `double` |

- In the second row musl has nothing for 128 bits: it calls the function for `double`. So a number beyond `double`, such as
  `expl(1000)`, is infinity on the Nano. The third row does that everywhere.
- The other functions of complex `long double` use those of the first two rows.
- It is slow: on the Nano adding takes 1 us, multiplying 3, `sqrtl` 5, dividing 36 and `sinl` 50.
- Dividing always rounds to the nearest. The others follow `fesetround`, which is in `core.1`.

## When the program is wrong

`assert` and `abort` are in `res2h.1`, so a program can use them without loading `core.1`.

- **`assert`** writes one line in the program's `error`, at most 256 bytes, and then calls `abort`. Without an
  `error`, only the crash tells:

```
Assertion failed: volume > 0 (song.c: play: 42)
```

- **`abort`** is a crash, and [the log](../user/pc-link.md#log) has it, `in abort`. What waits in the buffers of `stdio.h`
  is lost, and there is no `SIGABRT`.

## Descriptors

`library/c/descriptors.h` has the numbers that POSIX gives to open files, each for a stream of the kernel. `FILE` uses them,
and so does the [POSIX library](posix.md): they are exported for it. After an error each function returns -1, with `errno`.

| Function | |
|---|---|
| `descriptor_open` | opens a path with the flags of `fcntl.h`, and gives the lowest free number. `/dev/tty` is [this program's terminal](posix.md#the-terminal) |
| `descriptor_add` | gives a number to a stream that is already open, such as one end of a pipe |
| `descriptor_add_folder` | the same for a folder, which has no stream, only its path |
| `descriptor_add_record` | the same for what is more than a stream, such as a [socket](posix.md#sockets): a record of the POSIX library, with its own functions to read, write and close. Its stream can come later, and change |
| `descriptor_hold`, `descriptor_release` | that record, which isn't freed between the two. `ENOTSOCK` if it has none |
| `descriptor_read`, `descriptor_write` | as `read` and `write`, without a time limit, or without waiting after `O_NONBLOCK` |
| `descriptor_move` | as `lseek`. `ESPIPE` if it isn't a file |
| `descriptor_close` | as `close` |
| `descriptor_share` | as `dup`, `dup2` and `F_DUPFD`: one more number for what is open |
| `descriptor_replace` | gives one number what another has, which is then free |
| `descriptor_flags`, `descriptor_add_flags` | how it was opened; later also `O_APPEND` and `O_CLOEXEC` |
| `descriptor_set_flags` | the same, and also takes them off; `O_NONBLOCK` too |
| `descriptor_stream`, `descriptor_folder` | its stream, or the path of its folder |
| `descriptor_stream_to_write` | the same stream, but of `/dev/tty` and of a [named pipe](posix.md#named-pipes) opened for both, which are two, the one to write |
| `descriptor_held` | another stream that is open as long as this one, for a new program: of a named pipe |
| `descriptor_is_file` | whether it has an end and a position |
| `descriptor_terminal` | which terminal it is, as the POSIX library says: for programs without it, none |
| `descriptors_ask_all` | puts in the table all that the program was started with |
| `descriptors_begin_copy`, `descriptors_end_copy` | between them, what this thread does is on a copy of the table, for [a new program](posix.md#starting-programs); other threads don't see it |
| `descriptor_next` | goes through the open numbers |
| `descriptor_next_given` | goes through the numbers that a new program gets |
| `descriptors_set_hooks` | what the POSIX library does when nobody reads a pipe, and when an interruption ends a read, a write or a sleep; how a thread that can be cancelled waits; which streams are terminals, and how to read there; which are sockets, of those that the program was started with; what else to do when something that isn't a file is opened |

- **At most 1,024**, and the next one is `EMFILE`.
- **0, 1 and 2** are asked of `base2h` when first used. One that wasn't given is `/dev/null`.
- **What is opened only to write can't be read**: `EBADF`, though the kernel would allow it.
- **3 and up** may have been handed over by who started the program, with the number as the label. The kernel has no list of
  them, so each number is asked for once, when it is first used or could be the next free one. Asking for all takes 32 ms on
  the Nano.
- **`O_CLOEXEC`** belongs to the number; the other flags and the position to what is open, which several numbers can share.
- **`O_APPEND`**: the kernel writes each time at the end, also beside other programs, and that can't be taken off. Added later, it is a move to
  the end and then a write, and between the two another program may write.
- **A write that goes in only in part** says how much, and the error comes with the next one.
- **Closing a number ends the calls of other threads on it**, with `EBADF`.
- The table has a lock, which isn't held while a call waits. As `malloc`, they aren't for a function of
  `process_on_signal`, but for those [of the POSIX library](posix.md#inside-a-function).

## Errors

`error_to_errno`, in `library/c/errors.h`, turns an [`Error`](drivers.md#errors) of the kernel into a number of `errno.h`. What has
no better one is `EIO`. A new error of the kernel doesn't compile until it has a line in `errors.c`.

## Threads

- **`errno` is each thread's own**, however the thread was started. It is the first thing in the thread's record, where the
  [POSIX library](posix.md#threads) also keeps what it knows of the thread (`library/c/thread-record.h`).
- On the Nano the register `tp` has the record's address, so `errno` takes 0.07 us. The kernel starts each thread with 0 there, and
  the first use then looks for a record. In the emulator that register is Linux's, so the library asks the kernel for the thread's number each time.
- There are records for 64 threads besides the main one. A new thread gets a free one, or that of a thread that the kernel no longer
  has. Only if all 64 still run, it shares that of the oldest one that isn't of `pthread_create`.
- `malloc`, `atexit`, `at_quick_exit` and `random`, with their companions, can be called by several threads at once.
  A thread that has to wait for another sleeps 1 ms and tries again (`library/c/lock.c`): these locks are only held for a moment. Those of
  `pthread.h` have a real queue.
- **A function of [`process_on_signal`](process.md#being-interrupted) must not call those**, nor what uses them, such as
  `strdup`. The thread that it interrupts may be inside `malloc`, with its lock, and the function would wait for it
  forever. The POSIX library knows when that is so, by `library/c/locks.h`, and [runs its functions later](posix.md#inside-a-function).

## Where the arithmetic comes from

The Nano's processor calculates with whole numbers of 32 bits and with `float`. For the rest GCC calls a function:

| | On the Nano | In the emulator |
|---|---|---|
| `float`, 32 bits | The processor | The processor |
| `double`, and 64 bits | `res2h.1`, from LLVM's [compiler-rt](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/compiler-rt) | The processor, or GCC's own library |
| `long double`, 128 bits | `rare-math.1`, from GCC's own library, and the division is ours; to and from `double` in `core.1` | The processor, or GCC's own library |
| Multiplying and dividing complex numbers | `rare-math.1`, from compiler-rt, and ours for `long double` | GCC's own library |

- Any program or library that is linked with `res2h.1` can calculate with `double`. A division takes about 0.5 us on
  the Nano.
- For `double`, GCC's own library isn't used on the Nano: its division reads a table at a fixed address, and a shared
  library can be anywhere. What is used of it for `long double` is hidden there, so the `Makefile` gives it other names
  (`LONG_DOUBLE` and `LONG_DOUBLE_ARITHMETIC` in `library/files.mk`), and `library/c/long-double.c` and
  `long-double-arithmetic.c` export it. Its division of `long double` reads a table too, so
  `library/c/divide-long-double.c` has one that goes bit by bit.
- `double` always rounds to the nearest, whatever rounding the processor has for `float`.
- The results are those of the PC, to the last bit, also with infinities and the smallest numbers. A NaN may have
  other bits.

## A program that uses it

It is compiled with musl's public headers only, and not the compiler's own:

- `-nostdinc`, and these folders, in this order: `third_party/musl/arch/<processor>`, `third_party/musl/arch/generic`,
  `build/pc/lib/include` or `build/nano/lib/include`, `third_party/musl/include`. The processor is `riscv32`, `x86_64` or
  `aarch64`.
- The kernel's headers, if it needs them, with `-iquote kernel`, so that `<wait.h>` is musl's and `"wait.h"` the
  kernel's.
- `-fPIC -fvisibility=hidden -fno-stack-protector`, as every program.

It is linked with `library/c/start.c` and with the library, such as `-Lbuild/nano/lib -l:res2h.1`. Each program and
library names all the libraries that it uses, since the loader looks only in those.

`core.1`, `text.1` and `math.1` go between `-Wl,--as-needed` and `-Wl,--no-as-needed`, so a program that uses nothing of
one of them doesn't load it.

A test program in `test/programs/` does all that with one line in the `Makefile`:

```
LIBRARIES_c-strings := res2h.1
```

The name begins with `c-`, `posix-` ([compared with Linux](posix.md#tests)), `library-` or `try-`; those with `try-` also get `say()`, of `test/programs/say.h`, which
writes in the output while there is no `printf`. Without such a line a test program has no C library, as those that test the kernel.

## How a program starts and ends

`library/c/start.c` has the program's `program_entry`. It starts each library, then calls
`main(argc, argv, env)`. The third parameter has the variables that the program was started with, `"NAME=value"`, and
ends with NULL. A program with
`base2h.1` reads them with `getenv` and its companions: the library sets `environ` to that list before `main`.

What `main` returns goes to `exit`, which calls the functions of `atexit`, the last one first, and then ends the program
with [call 1](calls.md). `_Exit` and the kernel's call itself skip those functions.

A library has the way into the kernel from `library_entry`, in `library/shared/gate.c`, which then calls the library's
`library_begin`, if it has one: what it must do before `main`, as `base2h.1` and `core.1` do. It is hidden inside each
library, and a program has its own, in `start.c`.

## The files

| Folder | |
|---|---|
| `third_party/musl/` | musl's files, unchanged, and a `README.md` with the version and the security fixes |
| `library/c/adapted/` | musl's files that are changed here. The first line of each says what |
| `library/c/` | Ours |
| `library/res2h/` | Our [resource library](../developer/res2h.md) |
| `library/base2h/` | Our [C library](../developer/b2h-program.md) |
| `library/soundfiles/` | Our [library for sound files](../developer/soundfiles.md) |
| `library/shared/` | Ours too, and compiled into each library, hidden: the way into the kernel, its calls as functions (`calls.h`), a path as its folder and key there (`folder-key.h`), a connection's entry in `/net` (`network-entry.h`), and the mark |
| `third_party/minimp3/` | The MP3 decoder, unchanged, with a `README.md`; `library/soundfiles/mp3.c` includes it |
| `third_party/micromod/` | The MOD player, unchanged, with a `README.md`; `library/soundfiles/mod.c` includes it |
| `third_party/libxm/` | The XM player, unchanged, with a `README.md`; `library/soundfiles/libxm-*.c` include its files |
| `third_party/libvterm/` | The codes of a terminal, with one change, and a `README.md`; `library/terminal/` uses it |
| `third_party/compiler-rt/` | What GCC calls for `double`, 64 bits and complex numbers, unchanged, with a `README.md` |
| `library/files.mk` | The libraries of `/rom/lib`, the files that each is made of (for both platforms, and for one processor only), and the other libraries that it needs |

## Building

`make` builds the libraries for the emulator in `build/pc/lib/`, and `make nano` the board's in `build/nano/lib/`. Both
then [put them in the image](rom.md#the-script) of `/rom`. In the board's image they are without the symbols, from
`build/nano/lib/small/`; the others stay for `addr2line`, so a crash names the function:

```
program: ERROR: c-ends (3) crashed: read from 0x0, in strlen, strlen.c:17 of res2h.1
```

- musl's files and `library/c/` are compiled with musl's own flags and `-Os`, on both platforms. Never with the checks of `make test-threads` and
  `make test-memory`: `strlen` and others read a whole word at the end of a text, beyond it.
- `library/res2h/`, `library/base2h/` and `library/soundfiles/`, and `kernel/error.c` and `library/shared/folder-key.c`,
  are compiled as programs are, but with `-Os`, with musl's public headers, and with the checks of `make test-memory`.
  Only what their headers, such as `res2h.h`, declare can be seen from outside, and musl's names: the rest is hidden.
- `text.1` uses functions of `core.1` that musl hides too, such as `__intscan`, which reads the numbers of `wcstol`.
- `hidden`, which in musl keeps a function inside the library, does nothing here (`library/c/adapted/features.h`):
  another of our libraries may need it. That costs 0.6 KB. What `strtol` shares with `scanf` does stay inside
  `res2h.1` (`library-file-flags` in the `Makefile`): `core.1` has its own copy, which reads files.

- The files with a decoder of others inside (`LIBRARY_DECODERS` in `library/files.mk`) are compiled with `-O2`, since
  they take time while a program plays.
- libxm is C23, so its files are compiled with `-std=gnu23`. What it needs and musl doesn't have is in
  `library/soundfiles/`: two headers of C23 (`xm-compat/`), and `exp2f`, `log2f` and `sqrtf` (`xm-config.h`), so that
  the library doesn't need `math.1`.
- libxm trusts the lengths inside a file, and a damaged one would make it write outside of its memory.
  `library/soundfiles/xm-repair.c` goes through the file before it, and repairs or refuses it.

- [`library/terminal/`](../developer/terminal.md) and libvterm aren't a library: `TERMINAL_FILES` are compiled as our
  libraries are, with `-O2`, and linked into each program that `terminal-rules`, in the `Makefile`, names.

## Adding a function

1. Copy its file from musl to the same place in `third_party/musl/`, and add it to `library/files.mk`. If musl's page
   lists a security fix for it, apply it and write that in the `README.md` there.
2. If it must be changed, put it in `library/c/adapted/` instead, with what changed in the first line.
3. Nothing may call Linux: `test/pc/c-library.sh` fails if an instruction in the library does. The linker refuses a
   library that needs a function that it doesn't have.

A new header in `library/c/adapted/` takes the place of musl's, but `ccache` doesn't notice it and gives back the old
objects: build once with `CCACHE_RECACHE=1 make`.

## A newer musl

1. Copy the same files from it over those of `third_party/musl/`.
2. Compare the old and the new version of each file that is in `library/c/adapted/`, and bring the changes there by hand.
3. Look at the security fixes again, and update the `README.md`.

## Tests

- `test/kernel/c-library.c`, on both: the functions, with `test/programs/c-strings.c` and
  `c-calculations.c`; the arithmetic, with `c-arithmetic.c`; starting and ending, two programs
  at once and a crash inside the library, with `c-ends.c`; `malloc`, `errno` and what needs them, also
  with threads and with mistakes, with `c-memory.c`.
- The same file starts `c-descriptors.c` and `c-files.c`, for `core.1`: the errors and descriptors, and `stdio.h`, with pipes,
  threads, a card in memory and a full `/tmp`. They start themselves again for what needs two programs.
- `test/pc/c-pages.c`: the pages under `malloc` alone, with a false `memory_more`: 100,000 times in random order.
- `test/programs/c-arithmetic.py` writes what `c-arithmetic.c` compares with, when the tests are built: over 600 pairs
  of numbers, and what Python calculates with them. The program's result is then the line of what was wrong and, in the
  last three digits, the place in the table.
- `test/kernel/c-formats.c`, on both, starts `c-printf.c`, `c-decimals.c` and `c-assert.c`: `printf` and `scanf`, `strtod`, and `assert`. In the same way
  `c-printf.py` and `c-decimals.py` write about 270 formats and 350 texts, with what the PC's own C library makes of
  them. A case that differs is in the log, and the result is 10000 and its number.
- `test/kernel/c-math.c`, on both, starts `c-math.c`, which compares each function of `math.1` with about 40 numbers that
  `c-math.py` writes: mostly what Python and the PC's C library calculate. Each result that is too far is in the log, and
  then how long some functions take.
- `test/kernel/c-rare-math.c`, on both, starts `c-rare-math.c` for `rare-math.1`. `c-rare-math.py` writes what it compares
  with: 500 divisions of 128 bits and 50 other calculations, to the last bit, from exact fractions; five values of each
  function of `long double`, from series with 120 digits; and five of each complex one, from Python's `cmath`. The Nano's
  division is also compiled into this program in the emulator, so it is tested there on any processor.
- `test/kernel/c-text.c`, on both, starts `c-text.c`: about 80 regular expressions and 27 patterns for `fnmatch`, with what the PC's C
  library finds written beside them; wide characters in memory and files; and `iconv`. `c-text.py` writes what Python makes of a text in
  each character set, and a sum of every pair of bytes of the Asian ones, which the program also uses to see that nothing is
  written outside of its room. The tests' image of `/rom` lacks the table `hkscs`, which the test then puts on the card.
- `test/kernel/c-time.c`, on both, starts `c-time.c`: dates in ten zones against what `c-time.py` gets from the PC's C library,
  with each letter of `strftime`; the zone by setting; the clocks, sleeping, the locale, `fenv.h` and random bytes. The log
  has the time that `clock_gettime` takes.
- The log of `c-library` has the times: starting a program, dividing, sorting, `malloc`, `errno`, `putchar` and `fread`; and the most memory that
  `malloc` gives. That of `c-formats` has the time and the stack that `printf` takes.
- `test/user/c-library.py`, on both: with the system's own `/rom`, the name of the function that crashed, and
  a program that answers each line of its input, `c-answer.c`, and one that reads numbers and writes their average,
  `c-average.c`.
- `test/kernel/library-res2h.c`, on both: each function of `res2h`, with `test/programs/library-res2h.c`.
- `test/kernel/library-paths.c`, on both: what `res2h` does by path and what it creates, with
  `test/programs/library-paths.c`.
- `test/kernel/library-base2h.c`, on both: `base2h`, with `test/programs/library-program.c` and `library-folders.c`.
- `test/kernel/library-process.c`, on both: starting programs and signals in `base2h`, with
  `test/programs/library-process.c` and its children, `library-child.c`.
- `test/kernel/library-on-signal.c`, on both: the function of `b2h_signal_on`, with `test/programs/library-on-signal.c`
  and the same children. Most of its signals come while the program is inside `malloc` or has a lock.
- `test/kernel/library-threads.c`, on both: threads and locks in `base2h`, with `test/programs/library-threads.c`.
- `test/kernel/library-network.c`, on both: the network of `base2h` over 127.0.0.1, with
  `test/programs/library-network.c`. `test/kernel/library-network-fake.c`, only in the emulator, runs the same program with
  the network of `network-driver.h`, for what a real one doesn't do on demand.
- `test/user/library.py`, on both: the try-out programs, such as `test/programs/try-res2h.c`.
- `test/kernel/soundfiles.c`, only in the emulator: `soundfiles.1`, with `test/programs/soundfiles-wav.c` and
  `soundfiles-midi.c`, `soundfiles-mp3.c`, `soundfiles-mod.c` and `soundfiles-xm.c`, which read the files of
  `test/sound-files/`, in `/rom/sounds` of the tests' image; and what it hides, with `soundfiles-source.c` and `soundfiles-mp3-source.c`, which have its files
  compiled in, and a read and a `realloc` that fail when told; and `soundfiles-xm-math.c`, which compares the three functions
  for libxm with what Python calculates.
- `test/nano/soundfiles-speed.c`, on the board: what reading 10 s of MP3, of MOD and of XM takes, in the log, with
  `test/programs/soundfiles-speed.c`, which fails over half of a core. The files are inside that program, which writes them
  to `/tmp`, since the board's `/rom` has no files of the tests.
- `test/pc/terminal.c`, only on the PC and without the kernel: [the terminal's core](../developer/terminal.md), with the PC's
  own C library and GCC's checks of memory (`ALONE` in the `Makefile`): text, codes split at every byte, random bytes,
  colors, keys, sizes, and each `malloc` that fails.
- `test/pc/shell-words.c`, in the same way: how [the shell](../user/shell.md) reads a line, also random ones.
- `test/kernel/terminal-core.c`, on both: the same core in a program, `test/programs/terminal-core.c`, shorter.
- `test/nano/terminal-speed.c`, on the board: its memory and how fast text goes through it, in the log, with
  `test/programs/terminal-speed.c`.
- `test/pc/library-names.sh`: what our libraries export is what their headers declare, `core.1` has all of
  `stdio.h` but a list of what comes later, and `core.1`, `math.1` and `rare-math.1` have all of `math.h` and `complex.h`, each function once; and the same of the headers of `text.1`. A new library is one more line there.
- `test/pc/c-library-names.sh`: each function of standard C is in one library, or in the list of what comes later,
  `test/pc/c17-functions.txt`.
- `test/pc/c-library.sh`: no call to Linux, the libraries in the image, and a program without its library.
