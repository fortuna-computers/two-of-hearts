/* musl's src/setjmp/riscv32/setjmp.S. Changed: fsw in place of fsd, since the P4's
 * registers for decimals have 32 bits. */
.global __setjmp
.global _setjmp
.global setjmp
.type __setjmp, %function
.type _setjmp,  %function
.type setjmp,   %function
__setjmp:
_setjmp:
setjmp:
	sw s0,    0(a0)
	sw s1,    4(a0)
	sw s2,    8(a0)
	sw s3,    12(a0)
	sw s4,    16(a0)
	sw s5,    20(a0)
	sw s6,    24(a0)
	sw s7,    28(a0)
	sw s8,    32(a0)
	sw s9,    36(a0)
	sw s10,   40(a0)
	sw s11,   44(a0)
	sw sp,    48(a0)
	sw ra,    52(a0)

#ifndef __riscv_float_abi_soft
	fsw fs0,  56(a0)
	fsw fs1,  64(a0)
	fsw fs2,  72(a0)
	fsw fs3,  80(a0)
	fsw fs4,  88(a0)
	fsw fs5,  96(a0)
	fsw fs6,  104(a0)
	fsw fs7,  112(a0)
	fsw fs8,  120(a0)
	fsw fs9,  128(a0)
	fsw fs10, 136(a0)
	fsw fs11, 144(a0)
#endif

	li a0, 0
	ret
