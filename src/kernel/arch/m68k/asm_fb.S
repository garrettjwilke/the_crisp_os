| the crisp kernel — hand-tuned 68000 ASM framebuffer routines
|
| Designed for maximum throughput on a 7.83 MHz 68000 (and even faster on 68020):
| - fb_clear_asm:       unrolled 32-byte movem.l fill
| - fb_scroll_asm:      unrolled 32-byte movem.l copy
| - fb_blit_glyph8_asm: unrolled 8-row monochrome 8x8 glyph blit

	.text

| void fb_clear_asm(void *base, uint32_t longs, uint32_t pattern)
	.globl	fb_clear_asm
fb_clear_asm:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	movea.l	40(%sp),%a0		| base
	move.l	44(%sp),%d0		| longs
	move.l	48(%sp),%d1		| pattern

	| Fill d2-d7/a2-a3 with pattern for 32-byte chunks
	move.l	%d1,%d2
	move.l	%d1,%d3
	move.l	%d1,%d4
	move.l	%d1,%d5
	move.l	%d1,%d6
	move.l	%d1,%d7
	movea.l	%d1,%a2
	movea.l	%d1,%a3

	| Point a4 to end of 32-byte-aligned region (movem.l -(An) predecrements)
	move.l	%d0,%d1
	lsr.l	#3,%d1			| chunks of 8 longs (32 bytes)
	beq.s	clr_tail
	move.l	%d1,%a4
	lsl.l	#5,%d1			| bytes in bulk region
	lea	(%a0,%d1.l),%a1		| end pointer for predecrement store
	move.l	%a4,%d1
	subq.l	#1,%d1
clr_bulk:
	movem.l	%d2-%d7/%a2-%a3,-(%a1)
	dbra	%d1,clr_bulk

	| Advance a0 past bulk region
	move.l	%d0,%d1
	andi.l	#~7,%d1
	lsl.l	#2,%d1
	adda.l	%d1,%a0

clr_tail:
	andi.w	#7,%d0
	beq.s	clr_done
	subq.w	#1,%d0
clr_rem:
	move.l	%d2,(%a0)+
	dbra	%d0,clr_rem

clr_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts

| void fb_scroll_asm(void *dst, const void *src, uint32_t longs)
	.globl	fb_scroll_asm
fb_scroll_asm:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	movea.l	40(%sp),%a1		| dst
	movea.l	44(%sp),%a0		| src
	move.l	48(%sp),%d0		| longs

	move.l	%d0,%d1
	lsr.l	#3,%d1			| chunks of 8 longs (32 bytes)
	beq.s	scr_tail
	subq.l	#1,%d1
scr_bulk:
	movem.l	(%a0)+,%d2-%d7/%a2-%a3
	movem.l	%d2-%d7/%a2-%a3,(%a1)
	lea	32(%a1),%a1
	dbra	%d1,scr_bulk

scr_tail:
	andi.w	#7,%d0
	beq.s	scr_done
	subq.w	#1,%d0
scr_rem:
	move.l	(%a0)+,(%a1)+
	dbra	%d0,scr_rem

scr_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts

| void fb_fill_bytes_asm(void *dst, uint32_t nbytes, uint32_t pattern)
| pattern is a byte value in the low 8 bits; fills nbytes with that byte.
| d2 is callee-saved in the m68k ABI; -O2 callers keep loop state there.
	.globl	fb_fill_bytes_asm
fb_fill_bytes_asm:
	move.l	%d2,-(%sp)		| save callee-saved d2
	movea.l	8(%sp),%a0		| dst
	move.l	12(%sp),%d0		| nbytes
	move.l	16(%sp),%d1		| pattern byte
	tst.l	%d0
	beq.s	fillb_done
	andi.l	#0xFF,%d1
	move.l	%d1,%d2
	lsl.l	#8,%d2
	or.l	%d2,%d1
	move.l	%d1,%d2
	swap	%d2
	or.l	%d2,%d1			| d1 = pattern repeated 4 times

	| Align to even address
	move.l	%a0,%d2
	btst	#0,%d2
	beq.s	fillb_aligned
	move.b	%d1,(%a0)+
	subq.l	#1,%d0
	beq.s	fillb_done

fillb_aligned:
	move.l	%d0,%d2
	lsr.l	#2,%d2			| longs
	beq.s	fillb_tail
	subq.l	#1,%d2
fillb_long:
	move.l	%d1,(%a0)+
	dbra	%d2,fillb_long

fillb_tail:
	andi.l	#3,%d0
	beq.s	fillb_done
	subq.l	#1,%d0
fillb_byte:
	move.b	%d1,(%a0)+
	dbra	%d0,fillb_byte

fillb_done:
	move.l	(%sp)+,%d2		| restore d2
	rts

| void fb_xor_bytes_asm(void *dst, const void *src, uint32_t nbytes)
	.globl	fb_xor_bytes_asm
fb_xor_bytes_asm:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| src
	move.l	12(%sp),%d0		| nbytes
	tst.l	%d0
	beq.s	xorb_done
	subq.l	#1,%d0
xorb_loop:
	move.b	(%a1)+,%d1
	eor.b	%d1,(%a0)+
	dbra	%d0,xorb_loop
xorb_done:
	rts

| void fb_blit_glyph14_asm(void *dst, const uint8_t *glyph, uint32_t stride, uint32_t invert)
	.globl	fb_blit_glyph14_asm
fb_blit_glyph14_asm:
	movea.l	4(%sp),%a0		| dst
	movea.l	8(%sp),%a1		| glyph (14 bytes)
	move.l	12(%sp),%d0		| stride
	tst.l	16(%sp)			| invert?
	bne.s	blit14_inv

	.rept	13
	move.b	(%a1)+,(%a0)
	adda.l	%d0,%a0
	.endr
	move.b	(%a1)+,(%a0)
	rts

blit14_inv:
	.rept	13
	move.b	(%a1)+,%d1
	not.b	%d1
	move.b	%d1,(%a0)
	adda.l	%d0,%a0
	.endr
	move.b	(%a1)+,%d1
	not.b	%d1
	move.b	%d1,(%a0)
	rts
