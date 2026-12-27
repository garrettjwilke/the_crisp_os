| the crisp kernel — 68000 mouse cursor save/restore/blit/move
|
| All entry points take fb_cursor_op_t *:
|   0 fb, 4 stride, 8 width, 10 height, 12 x, 14 y,
|   16 old_x, 18 old_y, 20 mask, 24 ink, 28 save
|
| The save strip is 16 rows of 3 bytes, byte-aligned at (x >> 3).
| Edge paths write or read only bytes that exist on the framebuffer.

	.text

	.equ	OP_FB,		0
	.equ	OP_STRIDE,	4
	.equ	OP_WIDTH,	8
	.equ	OP_HEIGHT,	10
	.equ	OP_X,		12
	.equ	OP_Y,		14
	.equ	OP_OLDX,	16
	.equ	OP_OLDY,	18
	.equ	OP_MASK,	20
	.equ	OP_INK,		24
	.equ	OP_SAVE,	28

| d0 = x, d1 = y, a2 = op.  Returns Z if the 16x3 strip is fully on screen.
cursor_fast_ok:
	tst.w	%d0
	bmi	cfo_no
	tst.w	%d1
	bmi	cfo_no
	move.w	%d1,%d2
	addi.w	#16,%d2
	cmp.w	OP_HEIGHT(%a2),%d2
	bgt	cfo_no
	move.w	%d0,%d2
	asr.w	#3,%d2
	bmi	cfo_no
	addq.w	#2,%d2
	cmp.w	OP_STRIDE+2(%a2),%d2	| stride is uint32 at +4; low word at +6
	bge	cfo_no
	moveq	#1,%d2
	rts
cfo_no:
	moveq	#0,%d2
	rts

| a0 = fb + row, d3 = byte x index, d4 = stride.  a1 = save ptr for this caller's col loop.
| Save 3 bytes at (x,y) into (a1), clipping.
cursor_save_row:
	moveq	#2,%d5
csr_col:
	clr.b	(%a1)
	tst.w	%d3
	bmi	csr_next
	cmp.w	OP_STRIDE+2(%a2),%d3
	bge	csr_next
	move.b	(%a0,%d3.w),(%a1)
csr_next:
	addq.l	#1,%a1
	addq.w	#1,%d3
	dbra	%d5,csr_col
	rts

cursor_restore_row:
	moveq	#2,%d5
crr_col:
	tst.w	%d3
	bmi	crr_next
	cmp.w	OP_STRIDE+2(%a2),%d3
	bge	crr_next
	move.b	(%a1),(%a0,%d3.w)
crr_next:
	addq.l	#1,%a1
	addq.w	#1,%d3
	dbra	%d5,crr_col
	rts

| void fb_cursor_save_asm(const fb_cursor_op_t *op)
	.globl	fb_cursor_save_asm
fb_cursor_save_asm:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	movea.l	36(%sp),%a2
	move.w	OP_X(%a2),%d0
	move.w	OP_Y(%a2),%d1
	bsr	cursor_fast_ok
	beq	fcs_slow
	movea.l	OP_SAVE(%a2),%a0
	movea.l	OP_FB(%a2),%a1
	move.w	%d1,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a1
	move.w	%d0,%d2
	asr.w	#3,%d2
	adda.w	%d2,%a1
	move.l	OP_STRIDE(%a2),%d0
	moveq	#15,%d1
fcs_fast:
	move.b	(%a1),(%a0)+
	move.b	1(%a1),(%a0)+
	move.b	2(%a1),(%a0)+
	adda.l	%d0,%a1
	dbra	%d1,fcs_fast
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts
fcs_slow:
	movea.l	OP_SAVE(%a2),%a3
	moveq	#15,%d7
	move.w	OP_Y(%a2),%d6
fcs_row:
	move.w	%d6,%d1
	cmp.w	#0,%d1
	blt	fcs_zero
	cmp.w	OP_HEIGHT(%a2),%d1
	bge	fcs_zero
	movea.l	OP_FB(%a2),%a0
	move.w	%d1,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a0
	movea.l	%a3,%a1
	move.w	OP_X(%a2),%d3
	asr.w	#3,%d3
	bsr	cursor_save_row
	bra	fcs_next
fcs_zero:
	clr.b	(%a3)
	clr.b	1(%a3)
	clr.b	2(%a3)
fcs_next:
	addq.l	#3,%a3
	addq.w	#1,%d6
	dbra	%d7,fcs_row
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts

| void fb_cursor_restore_asm(const fb_cursor_op_t *op)
	.globl	fb_cursor_restore_asm
fb_cursor_restore_asm:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	movea.l	36(%sp),%a2
	move.w	OP_X(%a2),%d0
	move.w	OP_Y(%a2),%d1
	bsr	cursor_fast_ok
	beq	fcr_slow
	movea.l	OP_FB(%a2),%a0
	move.w	%d1,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a0
	move.w	%d0,%d2
	asr.w	#3,%d2
	adda.w	%d2,%a0
	movea.l	OP_SAVE(%a2),%a1
	move.l	OP_STRIDE(%a2),%d0
	moveq	#15,%d1
fcr_fast:
	move.b	(%a1)+,(%a0)
	move.b	(%a1)+,1(%a0)
	move.b	(%a1)+,2(%a0)
	adda.l	%d0,%a0
	dbra	%d1,fcr_fast
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts
fcr_slow:
	movea.l	OP_SAVE(%a2),%a3
	moveq	#15,%d7
	move.w	OP_Y(%a2),%d6
fcr_row:
	move.w	%d6,%d1
	cmp.w	#0,%d1
	blt	fcr_skip
	cmp.w	OP_HEIGHT(%a2),%d1
	bge	fcr_skip
	movea.l	OP_FB(%a2),%a0
	move.w	%d1,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a0
	movea.l	%a3,%a1
	move.w	OP_X(%a2),%d3
	asr.w	#3,%d3
	bsr	cursor_restore_row
fcr_skip:
	addq.l	#3,%a3
	addq.w	#1,%d6
	dbra	%d7,fcr_row
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts

| Blit one row. d6 = py, a3 = save row. Uses op mask/ink indexed by row.
cursor_blit_row:
	move.w	OP_Y(%a2),%d0
	move.w	%d6,%d1
	sub.w	%d0,%d1			| row 0..15
	movea.l	OP_MASK(%a2),%a0
	movea.l	OP_INK(%a2),%a1
	adda.w	%d1,%a0
	adda.w	%d1,%a0
	adda.w	%d1,%a1
	adda.w	%d1,%a1
	moveq	#0,%d0
	move.w	(%a0),%d0
	lsl.l	#8,%d0
	move.w	OP_X(%a2),%d2
	andi.w	#7,%d2
	lsr.l	%d2,%d0			| mask 24
	moveq	#0,%d1
	move.w	(%a1),%d1
	lsl.l	#8,%d1
	lsr.l	%d2,%d1			| ink 24

	movea.l	OP_FB(%a2),%a0
	move.w	%d6,%d3
	mulu.w	OP_STRIDE+2(%a2),%d3
	adda.l	%d3,%a0
	move.w	OP_X(%a2),%d3
	asr.w	#3,%d3

	| byte 0
	move.l	%d0,%d4
	lsr.l	#8,%d4
	lsr.l	#8,%d4
	move.l	%d1,%d5
	lsr.l	#8,%d5
	lsr.l	#8,%d5
	bsr	cursor_blit_byte
	| byte 1
	addq.w	#1,%d3
	move.l	%d0,%d4
	lsr.l	#8,%d4
	move.l	%d1,%d5
	lsr.l	#8,%d5
	move.b	1(%a3),%d7
	bsr	cursor_blit_byte_sv
	| byte 2
	addq.w	#1,%d3
	move.l	%d0,%d4
	move.l	%d1,%d5
	move.b	2(%a3),%d7
	bsr	cursor_blit_byte_sv
	rts

| d3 = byte index, d4 = mask byte, d5 = ink byte, a0 = row base, a3 = save row
cursor_blit_byte:
	move.b	(%a3),%d7
cursor_blit_byte_sv:
	tst.w	%d3
	bmi	cbb_done
	cmp.w	OP_STRIDE+2(%a2),%d3
	bge	cbb_done
	not.b	%d4
	and.b	%d4,%d7
	or.b	%d5,%d7
	move.b	%d7,(%a0,%d3.w)
cbb_done:
	rts

| void fb_cursor_blit_asm(const fb_cursor_op_t *op)
	.globl	fb_cursor_blit_asm
fb_cursor_blit_asm:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	movea.l	40(%sp),%a2
	move.w	OP_X(%a2),%d0
	move.w	OP_Y(%a2),%d1
	bsr	cursor_fast_ok
	beq	fcb_slow

	| On-screen fast path: 1 mulu.w total, zero per-byte bounds checks
	movea.l	OP_FB(%a2),%a0
	move.w	%d1,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a0
	move.w	%d0,%d2
	asr.w	#3,%d2
	adda.w	%d2,%a0
	move.w	%d0,%d2
	andi.w	#7,%d2			| shift 0..7
	movea.l	OP_MASK(%a2),%a1
	movea.l	OP_INK(%a2),%a4
	movea.l	OP_SAVE(%a2),%a3
	move.l	OP_STRIDE(%a2),%d6
	moveq	#15,%d7
fcb_fast:
	moveq	#0,%d0
	move.w	(%a1)+,%d0
	lsl.l	#8,%d0
	lsr.l	%d2,%d0
	not.l	%d0			| ~mask24
	moveq	#0,%d1
	move.w	(%a4)+,%d1
	lsl.l	#8,%d1
	lsr.l	%d2,%d1			| ink24
	move.b	2(%a3),%d3
	and.b	%d0,%d3
	or.b	%d1,%d3
	move.b	%d3,2(%a0)
	lsr.l	#8,%d0
	lsr.l	#8,%d1
	move.b	1(%a3),%d3
	and.b	%d0,%d3
	or.b	%d1,%d3
	move.b	%d3,1(%a0)
	lsr.l	#8,%d0
	lsr.l	#8,%d1
	move.b	(%a3),%d3
	and.b	%d0,%d3
	or.b	%d1,%d3
	move.b	%d3,(%a0)
	addq.l	#3,%a3
	adda.l	%d6,%a0
	dbra	%d7,fcb_fast
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts

fcb_slow:
	movea.l	OP_SAVE(%a2),%a3
	moveq	#15,%d7
	move.w	OP_Y(%a2),%d6
fcb_row:
	cmp.w	#0,%d6
	blt	fcb_skip
	cmp.w	OP_HEIGHT(%a2),%d6
	bge	fcb_skip
	movem.l	%d6-%d7/%a3,-(%sp)
	bsr	cursor_blit_row
	movem.l	(%sp)+,%d6-%d7/%a3
fcb_skip:
	addq.l	#3,%a3
	addq.w	#1,%d6
	dbra	%d7,fcb_row
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts

| void fb_cursor_restamp_asm(const fb_cursor_op_t *op)
| Save under (x,y) then blit. Used after present and shape changes.
	.globl	fb_cursor_restamp_asm
fb_cursor_restamp_asm:
	move.l	4(%sp),-(%sp)
	bsr	fb_cursor_save_asm
	addq.l	#4,%sp
	move.l	4(%sp),-(%sp)
	bsr	fb_cursor_blit_asm
	addq.l	#4,%sp
	rts

| void fb_cursor_move_asm(fb_cursor_op_t *op)
| old_x/old_y = current stamp, x/y = destination. SAVE holds the old strip
| on entry and the new strip on exit.
	.globl	fb_cursor_move_asm
fb_cursor_move_asm:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	movea.l	40(%sp),%a2

	| Copy old save to stack scratch (48 bytes).
	lea	-48(%sp),%sp
	movea.l	%sp,%a4
	movea.l	OP_SAVE(%a2),%a0
	moveq	#11,%d0
fcm_copy:
	move.l	(%a0)+,(%a4)+
	dbra	%d0,fcm_copy

	| Build new save at SAVE from framebuffer, then patch bytes that
	| still belong to the old strip.
	| Hoist row base pointer (1 mulu.w per visible row instead of per byte).
	movea.l	OP_SAVE(%a2),%a3
	moveq	#15,%d7
	move.w	OP_Y(%a2),%d6
fcm_newrow:
	move.w	OP_X(%a2),%d3
	asr.w	#3,%d3
	moveq	#2,%d5
	cmp.w	#0,%d6
	blt	fcm_newrow_off
	cmp.w	OP_HEIGHT(%a2),%d6
	bge	fcm_newrow_off
	movea.l	OP_FB(%a2),%a0
	move.w	%d6,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a0			| a0 = row base for all 3 bytes!
	move.w	%d6,%d4
	sub.w	OP_OLDY(%a2),%d4	| d4 = row - old_y (invariant across 3 bytes)
fcm_newcol:
	clr.b	(%a3)
	tst.w	%d3
	bmi	fcm_newnext
	cmp.w	OP_STRIDE+2(%a2),%d3
	bge	fcm_newnext
	| default: live framebuffer
	move.b	(%a0,%d3.w),(%a3)
	| override from old save if covered
	cmp.w	#0,%d4
	blt	fcm_newnext
	cmp.w	#16,%d4
	bge	fcm_newnext
	move.w	%d3,%d1
	move.w	OP_OLDX(%a2),%d2
	asr.w	#3,%d2
	sub.w	%d2,%d1
	cmp.w	#0,%d1
	blt	fcm_newnext
	cmp.w	#3,%d1
	bge	fcm_newnext
	move.w	%d4,%d0
	add.w	%d0,%d0
	add.w	%d4,%d0			| d0 = d4 * 3 (no mulu!)
	add.w	%d1,%d0
	move.b	(%sp,%d0.w),(%a3)
fcm_newnext:
	addq.l	#1,%a3
	addq.w	#1,%d3
	dbra	%d5,fcm_newcol
	bra.s	fcm_newrow_done
fcm_newrow_off:
	clr.b	(%a3)+
	clr.b	(%a3)+
	clr.b	(%a3)+
fcm_newrow_done:
	addq.w	#1,%d6
	dbra	%d7,fcm_newrow

	| Stamp new pointer first so Snow never sees a blank frame.
	move.l	%a2,-(%sp)
	bsr	fb_cursor_blit_asm
	addq.l	#4,%sp

	| Restore old bytes the new strip does not cover.
	moveq	#15,%d7
	move.w	OP_OLDY(%a2),%d6
	movea.l	%sp,%a4
fcm_oldrow:
	cmp.w	#0,%d6
	blt	fcm_oldskip
	cmp.w	OP_HEIGHT(%a2),%d6
	bge	fcm_oldskip
	movea.l	OP_FB(%a2),%a0
	move.w	%d6,%d2
	mulu.w	OP_STRIDE+2(%a2),%d2
	adda.l	%d2,%a0			| a0 = row base for all 3 bytes!
	move.w	OP_OLDX(%a2),%d3
	asr.w	#3,%d3
	moveq	#2,%d5
	move.w	%d6,%d4
	sub.w	OP_Y(%a2),%d4		| d4 = old_row - new_y
fcm_oldcol:
	| skip if this byte is inside the new strip
	cmp.w	#0,%d4
	blt	fcm_restore
	cmp.w	#16,%d4
	bge	fcm_restore
	move.w	%d3,%d1
	move.w	OP_X(%a2),%d2
	asr.w	#3,%d2
	sub.w	%d2,%d1
	cmp.w	#0,%d1
	blt	fcm_restore
	cmp.w	#3,%d1
	blt	fcm_oldnext
fcm_restore:
	tst.w	%d3
	bmi	fcm_oldnext
	cmp.w	OP_STRIDE+2(%a2),%d3
	bge	fcm_oldnext
	move.b	(%a4),(%a0,%d3.w)
fcm_oldnext:
	addq.l	#1,%a4
	addq.w	#1,%d3
	dbra	%d5,fcm_oldcol
	bra	fcm_oldcont
fcm_oldskip:
	addq.l	#3,%a4
fcm_oldcont:
	addq.w	#1,%d6
	dbra	%d7,fcm_oldrow

	| Stamp again so overlap stays correct after old restore.
	move.l	%a2,-(%sp)
	bsr	fb_cursor_blit_asm
	addq.l	#4,%sp

	lea	48(%sp),%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts
