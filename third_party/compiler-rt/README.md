# compiler-rt

The functions that GCC calls for what the Nano's processor can't calculate by itself: `double`, and division and
shifts of 64 bits. By the LLVM project. `res2h.1` has them on the Nano, for all programs and libraries:
[C library](../../doc/internals/c-library.md#where-the-arithmetic-comes-from). `rare-math.1` has the four for complex
numbers, `muldc3.c`, `divdc3.c`, `mulsc3.c` and `divsc3.c`.

- Version: 23.1.8, from https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.8/llvm-project-23.1.8.src.tar.xz
  (SHA-256 `3c29e3e3f31b01df916fabbbf3590bb1901e6e88f96daa1891f9722a33916433`).
- License: `LICENSE.TXT`, Apache 2.0 with LLVM's exceptions, so a program that has this code needn't say so.

Everything here is the authors', from `compiler-rt/lib/builtins`, in one folder: don't edit it. Only the files that
`library/files.mk` builds are here, and what they include.

`fp_mode.c` is the one for all processors, not `riscv/fp_mode.c`: `double` always rounds to the nearest. With the other
only adding and subtracting would follow the processor's rounding mode.
