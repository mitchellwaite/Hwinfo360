// HvxPeekCall: syscall 0, with the caller's arguments left in r3 to r7.

	.section .text.HvxPeekCall, "ax"
	.balign 4
	.globl	HvxPeekCall
	.type	HvxPeekCall, @function
HvxPeekCall:
	li	r0, 0
	sc
	blr
	.size	HvxPeekCall, . - HvxPeekCall
