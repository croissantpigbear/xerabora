# [new file]
# Entry of the Gecko C0 code. The code handler runs it once a frame with
# "mtlr r15; blrl": r15 is the address of this first instruction. After
# we return it still needs r4 and r15, and its main loop keeps state in
# other registers, so every register is saved here and put back (C
# would keep r14-r31 anyway; one stmw covers them all).
	.section .text.start, "ax"
	.globl _start
_start:
	stwu	r1, -0xA0(r1)
	stw	r0, 0x08(r1)
	mflr	r0
	stw	r0, 0xA4(r1)
	stmw	r2, 0x0C(r1)		# r2..r31 at 0x0C..0x83
	mfcr	r0
	stw	r0, 0x84(r1)
	mfctr	r0
	stw	r0, 0x88(r1)
	mfxer	r0
	stw	r0, 0x8C(r1)

	mr	r3, r15			# where this code runs
	bl	stub_frame

	lwz	r0, 0x8C(r1)
	mtxer	r0
	lwz	r0, 0x88(r1)
	mtctr	r0
	lwz	r0, 0x84(r1)
	mtcr	r0
	lmw	r2, 0x0C(r1)
	lwz	r0, 0xA4(r1)
	mtlr	r0
	lwz	r0, 0x08(r1)
	addi	r1, r1, 0xA0
	blr

# gcc's out-of-line epilogues at -Os (libgcc's crtsavres, the pieces this
# code uses): r11 is the caller's stack pointer.
	.globl _restgpr_27_x, _restgpr_28_x, _restgpr_29_x, _restgpr_30_x, _restgpr_31_x
_restgpr_27_x:	lwz	r27, -20(r11)
_restgpr_28_x:	lwz	r28, -16(r11)
_restgpr_29_x:	lwz	r29, -12(r11)
_restgpr_30_x:	lwz	r30, -8(r11)
_restgpr_31_x:	lwz	r0, 4(r11)
	lwz	r31, -4(r11)
	mtlr	r0
	mr	r1, r11
	blr
