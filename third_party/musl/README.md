# musl

The C library for programs, by Rich Felker and others: its headers, and the functions that need no operating system, with `malloc`.
How it is built, and what each of our libraries has of it: [C library](../../doc/internals/c-library.md).

- Version: 1.2.5, from https://musl.libc.org/releases/musl-1.2.5.tar.gz
  (SHA-256 `a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4`).
- License: `COPYRIGHT`, MIT.

Everything here is the authors', at its place in musl: don't edit it. The files that we change are copies in
`library/c/adapted/`, and ours are in `library/c/`.

| Here | |
|---|---|
| `include/` | The public headers, all of them, also those of what isn't built yet |
| `arch/` | Only `generic`, `riscv32` (the Nano), `x86_64` and `aarch64` (the emulator) |
| `src/include/`, `src/internal/` | The headers of the inside. The `.c` files of `src/internal` come when they are built |
| `src/` | Only the files that `library/files.mk` builds, and what they include |
| `tools/mkalltypes.sed` | Makes `bits/alltypes.h` |

Left out: what is changed, in `library/c/adapted/`, such as `glue.h` and `malloc.c` of `src/malloc/mallocng`, and `getc.h`,
`putc.h` and 24 more files of `src/stdio`, and `floatscan.c`, `strtod.c`, `wcstod.c`, `iconv.c`, `open_wmemstream.c`, `nftw.c` and `__tz.c`: the others there would find the unchanged headers first; the assembly of `src/string` for x86-64 and AArch64, since the emulator then runs the same code as the Nano; `catanl.c` of `src/complex`; in `src/math`, the files for one processor that say nothing else than the general ones;
the start of programs (`crt`), the loader of Linux (`ldso`), and musl's own `configure` and `Makefile`.

## Security fixes

https://musl.libc.org, "Advisories", lists what affects 1.2.5 (seen 2027-01-02). Each is applied to musl's file by
whoever brings it. So `src/stdlib/qsort.c` and `src/regex/regcomp.c` are the only files here that differ from 1.2.5, and
`src/locale/gb18030utf.h` the only one that it doesn't have:

| | File | |
|---|---|---|
| CVE-2026-40200 | `qsort`, with 32 bits | Applied: the three patches of https://www.openwall.com/lists/musl/2026/04/10/3 |
| CVE-2026-107891 | `regcomp`, two patches | Applied: https://www.openwall.com/lists/musl/2026/10/21/1/1 and https://www.openwall.com/lists/musl/2026/12/29/1/1 |
| CVE-2026-6042 | `iconv` | Applied in `library/c/adapted/iconv.c`, with the new `gb18030utf.h`: https://www.openwall.com/lists/musl/2026/04/03/2/1 |
| CVE-2025-26519 | `iconv`, two patches | Applied in the same file: https://www.openwall.com/lists/musl/2025/02/13/1/1 and https://www.openwall.com/lists/musl/2025/02/13/1/2 |
| OVE-20261229-0001 | `if_nameindex`, `getifaddrs` | The files aren't here: ours are in `library/posix/interfaces.c` |
