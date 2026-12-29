| the crisp kernel — IWM transfer loops and GCR decoding
|
| An 800K drive moves one byte about every 16 us, roughly 125 clocks on
| a 7.8 MHz 68000. The transfer loops run with interrupts masked.

	.text

	.equ	Q6L, 0xDFF9FF
	.equ	Q6H, 0xDFFBFF
	.equ	Q7L, 0xDFFDFF
	.equ	Q7H, 0xDFFFFF
	.equ	WAIT_MAX, 700
	.equ	SCAN_MAX, 2400

| Request block shared with floppy.c (iwm_capture_t).
	.equ	C_MAP, 0
	.equ	C_WANT, 4
	.equ	C_HDRS, 8
	.equ	C_BYTES, 12
	.equ	C_LAST, 16
	.equ	C_SPARE, 24
	.equ	C_COPIED, 28

	.macro	NEXTBYTE
	move.w	%d6,%d5
.Lnb\@:
	move.b	(%a0),%d0
	bmi.s	.Lnbok\@
	dbra	%d5,.Lnb\@
	bra	.Lnodata
.Lnbok\@:
	.endm

| int floppy_iwm_capture(iwm_capture_t *req)
| Stores each wanted sector as it passes: 7 header bytes, then the 706
| bytes that follow the data mark. The map entry is cleared once stored.
| Returns 0 when done, 1 if the drive sends nothing, 2 if no header came.
	.globl	floppy_iwm_capture
floppy_iwm_capture:
	movem.l	%d2-%d7/%a2-%a5,-(%sp)
	move.l	44(%sp),%a4
	move.l	C_MAP(%a4),%a3
	lea	Q6L,%a0
	tst.b	Q7L
	move.w	#WAIT_MAX,%d6
	moveq	#0,%d0
	moveq	#0,%d7
	moveq	#0,%d4			| headers seen

.Lscan:
	move.w	#SCAN_MAX,%d3
.Lscan1:
	NEXTBYTE
	addq.l	#1,%d7
	subq.w	#1,%d3
	beq	.Lnomark
.Lscan2:
	cmp.b	#0xD5,%d0
	bne.s	.Lscan1
	NEXTBYTE
	cmp.b	#0xAA,%d0
	bne.s	.Lscan2
	NEXTBYTE
	cmp.b	#0x96,%d0
	bne.s	.Lscan2

	addq.w	#1,%d4
	lea	C_LAST(%a4),%a1
	NEXTBYTE
	move.b	%d0,(%a1)+		| track
	NEXTBYTE
	move.b	%d0,(%a1)+		| sector
	move.w	%d0,%d2
	lsl.w	#2,%d2
	move.l	(%a3,%d2.w),%d1		| slot for this sector
	NEXTBYTE
	move.b	%d0,(%a1)+		| side
	NEXTBYTE
	move.b	%d0,(%a1)+		| format
	NEXTBYTE
	move.b	%d0,(%a1)+		| checksum
	NEXTBYTE
	move.b	%d0,(%a1)+		| DE
	NEXTBYTE
	move.b	%d0,(%a1)+		| AA
	moveq	#10,%d0
	add.l	%d0,%d7
	moveq	#0,%d0

	| The gap after the header leaves time for bookkeeping.
	subq.l	#1,C_HDRS(%a4)
	bmi	.Ldone
	tst.l	%d1
	beq	.Lscan
	move.l	%d1,%a2
	lea	C_LAST(%a4),%a1
	move.l	(%a1)+,(%a2)+
	move.l	(%a1),(%a2)+
	subq.l	#1,%a2

	moveq	#63,%d3
.Lgap:
	NEXTBYTE
	cmp.b	#0xD5,%d0
	dbeq	%d3,.Lgap
	bne	.Lscan
	NEXTBYTE
	cmp.b	#0xAA,%d0
	bne	.Lscan
	NEXTBYTE
	cmp.b	#0xAD,%d0
	bne	.Lscan

	move.w	#705,%d3
	moveq	#0,%d1
.Lfield:
	move.w	%d6,%d5
.Lfwait:
	move.b	(%a0),%d0
	dbmi	%d5,.Lfwait
	bpl	.Lnodata
	move.b	%d0,(%a2)+
	sub.w	%d5,%d1
	dbra	%d3,.Lfield

	| d1 = -(sum of d5) mod 65536; spare = 706 * WAIT_MAX + d1
	add.w	#(706*WAIT_MAX)&0xFFFF,%d1
	add.l	%d1,C_SPARE(%a4)
	add.l	#706,C_COPIED(%a4)
	add.l	#716,%d7
	clr.l	(%a3,%d2.w)
	subq.l	#1,C_WANT(%a4)
	bne	.Lscan
.Ldone:
	moveq	#0,%d0
	bra.s	.Lout
.Lnomark:
	moveq	#2,%d0
	tst.w	%d4
	beq.s	.Lout
	moveq	#0,%d0
	bra.s	.Lout
.Lnodata:
	moveq	#1,%d0
.Lout:
	move.l	%d7,C_BYTES(%a4)
	movem.l	(%sp)+,%d2-%d7/%a2-%a5
	rts

| int floppy_iwm_write(const uint8_t *src, int len, int reps)
| Sends len bytes reps times in one continuous write. Bytes go out
| unchanged: the self-sync pattern needs values below 0x80.
| Returns 0, 1 if the IWM stalled, 2 on underrun.
	.globl	floppy_iwm_write
floppy_iwm_write:
	movem.l	%d2-%d6/%a2-%a3,-(%sp)
	move.l	32(%sp),%a3
	move.l	36(%sp),%d3
	move.l	40(%sp),%d4
	lea	Q6H,%a0
	lea	Q6L,%a2
	move.w	#WAIT_MAX,%d6
	subq.w	#1,%d3
	subq.w	#1,%d4
	move.l	%a3,%a1
	move.w	%d3,%d1
	tst.b	(%a0)
	move.b	(%a1)+,Q7H
	subq.w	#1,%d1
.Lwbyte:
	move.b	(%a1)+,%d0
	move.w	%d6,%d2
.Lwwait:
	tst.b	(%a2)
	dbmi	%d2,.Lwwait
	bpl.s	.Lwstall
	move.b	%d0,(%a0)
	dbra	%d1,.Lwbyte
	move.l	%a3,%a1
	move.w	%d3,%d1
	dbra	%d4,.Lwbyte

| Judge the underrun flag from the same sample that shows the buffer
| free. A later sample can land after the last byte has drained and
| report an underrun that never happened.
	move.w	%d6,%d2
.Lwlast:
	move.b	(%a2),%d5
	dbmi	%d2,.Lwlast
	bpl.s	.Lwstall
	moveq	#0,%d0
	bra.s	.Lwend
.Lwstall:
	move.b	(%a2),%d5
	moveq	#1,%d0
.Lwend:
	tst.b	Q7L
	btst	#6,%d5
	bne.s	.Lwout
	moveq	#2,%d0
.Lwout:
	movem.l	(%sp)+,%d2-%d6/%a2-%a3
	rts

| int floppy_gcr_decode(const uint8_t *in, uint8_t *out, const uint8_t *tab, uint8_t *sums)
| Decodes 699 GCR bytes into 524 bytes (12 tag + 512 data) and stores
| the three running checksums. Returns 0, or -1 on a non-GCR byte.
	.macro	GCRNIB reg
	moveq	#0,\reg
	move.b	(%a0)+,\reg
	move.b	(%a2,\reg\().w),\reg
	bmi	.Lgbad
	.endm

	.macro	GCRGROUP last
	GCRNIB	%d0
	GCRNIB	%d1
	GCRNIB	%d2
	.if \last == 0
	GCRNIB	%d3
	.endif
	lsl.b	#2,%d0
	move.b	%d0,%d7
	and.b	#0xC0,%d7
	or.b	%d7,%d1
	lsl.b	#2,%d0
	move.b	%d0,%d7
	and.b	#0xC0,%d7
	or.b	%d7,%d2
	.if \last == 0
	lsl.b	#2,%d0
	or.b	%d0,%d3
	.endif
	add.b	%d6,%d6			| rotate c, carry into X
	bcc.s	.Lgr\@
	or.b	#1,%d6			| OR leaves X set
.Lgr\@:
	eor.b	%d6,%d1
	addx.b	%d1,%d4
	move.b	%d1,(%a1)+
	eor.b	%d4,%d2
	addx.b	%d2,%d5
	move.b	%d2,(%a1)+
	.if \last == 0
	eor.b	%d5,%d3
	addx.b	%d3,%d6
	move.b	%d3,(%a1)+
	.endif
	.endm

	.globl	floppy_gcr_decode
floppy_gcr_decode:
	movem.l	%d2-%d7/%a2,-(%sp)
	movem.l	32(%sp),%a0-%a2
	moveq	#0,%d4
	moveq	#0,%d5
	moveq	#0,%d6
	move.w	#173,-(%sp)
.Lgloop:
	GCRGROUP 0
	subq.w	#1,(%sp)
	bpl	.Lgloop
	GCRGROUP 1
	addq.l	#2,%sp
	move.l	44(%sp),%a0
	move.b	%d4,(%a0)+
	move.b	%d5,(%a0)+
	move.b	%d6,(%a0)
	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d7/%a2
	rts
.Lgbad:
	addq.l	#2,%sp
	moveq	#-1,%d0
	movem.l	(%sp)+,%d2-%d7/%a2
	rts
