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
	| 32-byte movem fill when the run is long enough to pay for the setup
	cmpi.l	#32,%d0
	bcs.s	fillb_longs
	movem.l	%d3-%d7/%a2-%a4,-(%sp)
	move.l	%d1,%d2
	move.l	%d1,%d3
	move.l	%d1,%d4
	move.l	%d1,%d5
	move.l	%d1,%d6
	move.l	%d1,%d7
	movea.l	%d1,%a2
	movea.l	%d1,%a3
	move.l	%d0,%d1
	lsr.l	#5,%d1
fillb_32:
	movem.l	%d2-%d7/%a2-%a3,(%a0)
	lea	32(%a0),%a0
	subq.l	#1,%d1
	bne.s	fillb_32
	andi.l	#31,%d0
	move.l	%d2,%d1			| restore pattern long
	movem.l	(%sp)+,%d3-%d7/%a2-%a4

fillb_longs:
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

| void fb_vline_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y, uint32_t h)
| Sets black pixels. Caller has already clipped.
| d2 is callee-saved; -O2 callers keep window and loop state there.
	.globl	fb_vline_asm
fb_vline_asm:
	move.l	%d2,-(%sp)
	movea.l	8(%sp),%a0
	move.l	12(%sp),%d0		| stride
	move.l	16(%sp),%d1		| x
	move.l	20(%sp),%d2		| y
	movea.l	24(%sp),%a1		| h, saved in a1 after mul
	move.w	%d2,%d2
	mulu.w	%d0,%d2
	adda.l	%d2,%a0
	move.l	%d1,%d2
	lsr.l	#3,%d2
	adda.l	%d2,%a0
	andi.w	#7,%d1
	moveq	#7,%d2
	sub.w	%d1,%d2
	moveq	#0,%d1
	bset	%d2,%d1			| mask = 0x80 >> (x & 7)
	move.l	%a1,%d2
	beq.s	vl_done
	subq.l	#1,%d2
vl_loop:
	or.b	%d1,(%a0)
	adda.l	%d0,%a0
	subq.l	#1,%d2
	bcc.s	vl_loop
vl_done:
	move.l	(%sp)+,%d2
	rts

| void fb_invert_rect_asm(uint8_t *base, uint32_t stride,
|                         uint32_t x, uint32_t y, uint32_t w, uint32_t h)
| Caller has already clipped the rectangle to the framebuffer.
	.globl	fb_invert_rect_asm
fb_invert_rect_asm:
	movem.l	%d2-%d7/%a2,-(%sp)
	movea.l	32(%sp),%a2		| base
	move.l	36(%sp),%d7		| stride
	move.l	40(%sp),%d5		| x
	move.l	44(%sp),%d6		| y
	move.l	48(%sp),%d3		| w
	move.l	52(%sp),%d4		| h
	tst.l	%d4
	beq	invr_done
	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2

invr_row:
	movea.l	%a2,%a0
	move.l	%d5,%d0
	move.l	%d3,%d1
	bsr	invr_span
	adda.l	%d7,%a2
	subq.l	#1,%d4
	bne.s	invr_row
invr_done:
	movem.l	(%sp)+,%d2-%d7/%a2
	rts

| Invert bits [x, x+w) on scanline a0.
| Inputs: a0 = row base, d0 = x, d1 = w.
| Clobbers d0-d2/a0-a1. Preserves d3-d7/a2.
invr_span:
	tst.l	%d1
	beq	invr_span_done
	move.l	%d0,%d2			| x
	add.l	%d1,%d0			| x1
	move.l	%d2,%d1
	lsr.l	#3,%d1
	lea	(%a0,%d1.l),%a1		| first byte
	move.l	%d0,%d1
	subq.l	#1,%d1
	lsr.l	#3,%d1
	lea	(%a0,%d1.l),%a0		| last byte

	cmpa.l	%a0,%a1
	bne.s	invr_multi

	| One byte: (0xFF >> (x&7)) & (x1&7 ? 0xFF << (8-(x1&7)) : 0xFF)
	moveq	#-1,%d1
	move.w	%d2,%d2
	andi.w	#7,%d2
	lsr.b	%d2,%d1
	move.w	%d0,%d2
	andi.w	#7,%d2
	beq.s	invr_one
	moveq	#8,%d0
	sub.w	%d2,%d0
	moveq	#-1,%d2
	lsl.b	%d0,%d2
	and.b	%d2,%d1
invr_one:
	eor.b	%d1,(%a1)
	rts

invr_multi:
	| Leading partial byte
	move.w	%d2,%d1
	andi.w	#7,%d1
	beq.s	invr_mid
	moveq	#-1,%d2
	lsr.b	%d1,%d2
	eor.b	%d2,(%a1)+

invr_mid:
	| Full bytes up to, but not including, the last byte when x1 is unaligned;
	| if x1 is aligned the last byte is full and is included here.
	move.w	%d0,%d1
	andi.w	#7,%d1
	bne.s	invr_mid_cnt
	addq.l	#1,%a0
invr_mid_cnt:
	move.l	%a0,%d1
	sub.l	%a1,%d1
	ble.s	invr_tail
	| Align to even address for 68000-safe longword ops
	move.l	%a1,%d2
	btst	#0,%d2
	beq.s	invr_mid_even
	eori.b	#0xFF,(%a1)+
	subq.l	#1,%d1
	beq.s	invr_tail
invr_mid_even:
	move.l	%d1,%d2
	lsr.l	#2,%d2
	beq.s	invr_mid_rem
	subq.w	#1,%d2
invr_mid_long:
	not.l	(%a1)+
	dbra	%d2,invr_mid_long
invr_mid_rem:
	andi.w	#3,%d1
	beq.s	invr_tail
	subq.w	#1,%d1
invr_mid_byte:
	eori.b	#0xFF,(%a1)+
	dbra	%d1,invr_mid_byte

invr_tail:
	move.w	%d0,%d1
	andi.w	#7,%d1
	beq.s	invr_span_done
	moveq	#8,%d2
	sub.w	%d1,%d2
	moveq	#-1,%d1
	lsl.b	%d2,%d1
	eor.b	%d1,(%a0)
invr_span_done:
	rts

| void fb_fill_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
|                       uint32_t w, uint32_t h, uint32_t pattern)
| pattern is 0x00 or 0xFF. Caller has clipped.
| Masks and byte span are hoisted once outside the scanline loop.
	.globl	fb_fill_rect_asm
fb_fill_rect_asm:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	movea.l	36(%sp),%a2		| base
	move.l	40(%sp),%d7		| stride
	move.l	44(%sp),%d0		| x
	move.l	48(%sp),%d1		| y
	move.l	52(%sp),%d3		| w
	move.l	56(%sp),%d4		| h
	move.l	60(%sp),%d6		| pattern (0 or 0xFF)
	tst.l	%d4
	beq	fillr_done
	tst.l	%d3
	beq	fillr_done

	mulu.w	%d7,%d1
	adda.l	%d1,%a2			| row0 = base + y * stride

	move.l	%d0,%d1
	lsr.l	#3,%d1			| b0 = x >> 3
	adda.l	%d1,%a2			| a2 = &row0[b0]

	move.l	%d0,%d2
	add.l	%d3,%d2			| x1 = x + w
	move.l	%d2,%d3
	subq.l	#1,%d3
	lsr.l	#3,%d3			| b1 = (x1 - 1) >> 3
	sub.l	%d1,%d3			| d3 = span = b1 - b0

	| Head mask: 0xFF >> (x & 7)
	moveq	#-1,%d5
	andi.w	#7,%d0
	lsr.b	%d0,%d5			| d5.b = head_mask

	| Tail mask: (x1 & 7) ? (0xFF << (8 - (x1 & 7))) : 0xFF
	moveq	#-1,%d1
	andi.w	#7,%d2
	beq.s	fillr_tmask_ok
	moveq	#8,%d0
	sub.w	%d2,%d0
	lsl.b	%d0,%d1
fillr_tmask_ok:
	| d1.b = tail_mask, d5.b = head_mask
	subq.w	#1,%d4			| dbra count = h - 1

	tst.w	%d3
	bne.s	fillr_multi

	| Single-byte span: mask = head_mask & tail_mask
	and.b	%d1,%d5
	tst.b	%d6
	beq.s	fillr_1_clr
fillr_1_set:
	or.b	%d5,(%a2)
	adda.l	%d7,%a2
	dbra	%d4,fillr_1_set
	bra	fillr_done
fillr_1_clr:
	not.b	%d5
fillr_1_clrlp:
	and.b	%d5,(%a2)
	adda.l	%d7,%a2
	dbra	%d4,fillr_1_clrlp
	bra	fillr_done

fillr_multi:
	| d3 = span (>= 1). Interior full bytes = span - 1.
	| If head_mask == 0xFF, fold head into interior; if tail_mask == 0xFF, fold tail.
	move.b	%d1,%d2			| d2.b = tail_mask
	moveq	#0,%d1
	tst.b	%d6
	beq.s	fillr_pat_ready
	moveq	#-1,%d1			| d1 = 0xFFFFFFFF (or 0x00000000)
fillr_pat_ready:
	| d6.l = pat32, d5.b = head_mask (or 0 if folded), d2.b = tail_mask (or 0 if folded)
	move.l	%d1,%d6
	subq.w	#1,%d3			| d3 = interior byte count
	movea.l	%d3,%a3			| save interior count in a3
	cmpi.b	#0xFF,%d5
	bne.s	fillr_chk_tail
	moveq	#0,%d5			| no partial head
	addq.l	#1,%a3
fillr_chk_tail:
	cmpi.b	#0xFF,%d2
	bne.s	fillr_rows
	moveq	#0,%d2			| no partial tail
	addq.l	#1,%a3

fillr_rows:
	tst.b	%d6
	beq.s	fillr_rows_clr

	| --- Set (0xFF) multi-byte rows ---
fillr_set_row:
	movea.l	%a2,%a0
	tst.b	%d5
	beq.s	fillr_set_mid
	or.b	%d5,(%a0)+
fillr_set_mid:
	move.l	%a3,%d0
	beq.s	fillr_set_tail
#ifdef __mc68020__
	cmpi.w	#4,%d0
	bcs.s	fillr_set_rem
	move.l	%a0,%d1
	andi.w	#3,%d1
	beq.s	fillr_set_even
	neg.w	%d1
	addq.w	#4,%d1
	sub.w	%d1,%d0
	subq.w	#1,%d1
fillr_set_a4:
	move.b	%d6,(%a0)+
	dbra	%d1,fillr_set_a4
#else
	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	fillr_set_even
	move.b	%d6,(%a0)+
	subq.w	#1,%d0
	beq.s	fillr_set_tail
#endif
fillr_set_even:
	move.w	%d0,%d1
	lsr.w	#2,%d1
	beq.s	fillr_set_rem
	subq.w	#1,%d1
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
fillr_set_l:
	move.l	%d6,(%a0)+
	dbra	%d1,fillr_set_l
fillr_set_rem:
	andi.w	#3,%d0
	beq.s	fillr_set_tail
	subq.w	#1,%d0
fillr_set_b:
	move.b	%d6,(%a0)+
	dbra	%d0,fillr_set_b
fillr_set_tail:
	tst.b	%d2
	beq.s	fillr_set_next
	or.b	%d2,(%a0)
fillr_set_next:
	adda.l	%d7,%a2
	dbra	%d4,fillr_set_row
	bra.s	fillr_done

	| --- Clear (0x00) multi-byte rows ---
fillr_rows_clr:
	not.b	%d5			| inverted head mask (0xFF if none)
	not.b	%d2			| inverted tail mask (0xFF if none)
fillr_clr_row:
	movea.l	%a2,%a0
	cmpi.b	#0xFF,%d5
	beq.s	fillr_clr_mid
	and.b	%d5,(%a0)+
fillr_clr_mid:
	move.l	%a3,%d0
	beq.s	fillr_clr_tail
#ifdef __mc68020__
	cmpi.w	#4,%d0
	bcs.s	fillr_clr_rem
	move.l	%a0,%d1
	andi.w	#3,%d1
	beq.s	fillr_clr_even
	neg.w	%d1
	addq.w	#4,%d1
	sub.w	%d1,%d0
	subq.w	#1,%d1
fillr_clr_a4:
	move.b	%d6,(%a0)+
	dbra	%d1,fillr_clr_a4
#else
	move.l	%a0,%d1
	btst	#0,%d1
	beq.s	fillr_clr_even
	move.b	%d6,(%a0)+
	subq.w	#1,%d0
	beq.s	fillr_clr_tail
#endif
fillr_clr_even:
	move.w	%d0,%d1
	lsr.w	#2,%d1
	beq.s	fillr_clr_rem
	subq.w	#1,%d1
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
fillr_clr_l:
	move.l	%d6,(%a0)+
	dbra	%d1,fillr_clr_l
fillr_clr_rem:
	andi.w	#3,%d0
	beq.s	fillr_clr_tail
	subq.w	#1,%d0
fillr_clr_b:
	move.b	%d6,(%a0)+
	dbra	%d0,fillr_clr_b
fillr_clr_tail:
	cmpi.b	#0xFF,%d2
	beq.s	fillr_clr_next
	and.b	%d2,(%a0)
fillr_clr_next:
	adda.l	%d7,%a2
	dbra	%d4,fillr_clr_row

fillr_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts

| void fb_blit_glyph16_asm(uint8_t *dst, uint32_t stride, const uint16_t *rows,
|                          uint32_t height, uint32_t width, uint32_t shift,
|                          uint32_t mode)
| mode: 0 = transparent (OR ink), 1 = inverted opaque, 2 = opaque (black on white).
| dst points at the byte containing the glyph's left pixel. width <= 16,
| shift <= 7, so the glyph touches at most 3 bytes. Caller guarantees those
| bytes are inside the framebuffer.
	.globl	fb_blit_glyph16_asm
fb_blit_glyph16_asm:
	movem.l	%d2-%d7,-(%sp)
	movea.l	28(%sp),%a0		| dst
	move.l	32(%sp),%d7		| stride
	movea.l	36(%sp),%a1		| rows
	move.l	40(%sp),%d6		| height
	move.l	44(%sp),%d5		| width
	move.l	48(%sp),%d4		| shift
	move.l	52(%sp),%d3		| mode
	tst.l	%d6
	beq	blit16_done
	tst.l	%d5
	beq	blit16_done

	| mask = (0xFFFFFFFF << (32-width)) >> shift
	moveq	#32,%d0
	sub.l	%d5,%d0
	moveq	#-1,%d2
	lsl.l	%d0,%d2
	lsr.l	%d4,%d2			| d2 = pixel mask

#ifdef __mc68020__
	subq.w	#1,%d6
	tst.l	%d3
	bne.s	blit16_opaq_prep020

	.balignw	4, 0x4E71
blit16_trans020:
	moveq	#0,%d0
	move.w	(%a1)+,%d0
	swap	%d0
	lsr.l	%d4,%d0
	and.l	%d2,%d0
	move.l	%d0,%d1
	swap	%d1
	or.w	%d1,(%a0)
	lsr.w	#8,%d0
	or.b	%d0,2(%a0)
	adda.l	%d7,%a0
	dbra	%d6,blit16_trans020
	bra.s	blit16_done

blit16_opaq_prep020:
	move.l	%d2,%d5
	not.l	%d5			| d5 = keep mask (bytes 0..1 in high word, byte 2 in bits 15..8)
	move.l	%d5,%d0
	lsr.w	#8,%d0			| d0.b = keep byte 2
	swap	%d5			| d5.w = keep bytes 0..1
	cmpi.l	#1,%d3
	beq.s	blit16_inv_prep020
	move.b	%d0,%d3			| d3.b = keep byte 2

	.balignw	4, 0x4E71
blit16_opaq020:
	moveq	#0,%d0
	move.w	(%a1)+,%d0
	swap	%d0
	lsr.l	%d4,%d0
	and.l	%d2,%d0
	move.l	%d0,%d1
	swap	%d1
	and.w	%d5,(%a0)
	or.w	%d1,(%a0)
	lsr.w	#8,%d0
	and.b	%d3,2(%a0)
	or.b	%d0,2(%a0)
	adda.l	%d7,%a0
	dbra	%d6,blit16_opaq020
	bra.s	blit16_done

blit16_inv_prep020:
	move.b	%d0,%d3			| d3.b = keep byte 2
	.balignw	4, 0x4E71
blit16_inv020:
	moveq	#0,%d0
	move.w	(%a1)+,%d0
	swap	%d0
	lsr.l	%d4,%d0
	not.l	%d0
	and.l	%d2,%d0
	move.l	%d0,%d1
	swap	%d1
	and.w	%d5,(%a0)
	or.w	%d1,(%a0)
	lsr.w	#8,%d0
	and.b	%d3,2(%a0)
	or.b	%d0,2(%a0)
	adda.l	%d7,%a0
	dbra	%d6,blit16_inv020
#else
blit16_row:
	moveq	#0,%d0
	move.w	(%a1)+,%d0
	swap	%d0			| glyph in bits 31..16
	lsr.l	%d4,%d0			| d0 = shifted glyph

	tst.l	%d3
	bne.s	blit16_opaque

	| Transparent: OR ink bits. d0 holds the shifted glyph in bits 31..
	| byte 0 = bits 31-24, byte 1 = bits 23-16, byte 2 = bits 15-8.
	and.l	%d2,%d0
	move.l	%d0,%d1
	swap	%d1
	lsr.w	#8,%d1
	or.b	%d1,(%a0)
	move.l	%d0,%d1
	swap	%d1
	or.b	%d1,1(%a0)
	move.l	%d0,%d1
	lsr.l	#8,%d1
	or.b	%d1,2(%a0)
	bra.s	blit16_next

blit16_opaque:
	| Replace the glyph box: mode 1 = inverted, mode 2 = normal opaque
	move.l	%d0,%d1
	cmpi.l	#1,%d3
	bne.s	blit16_no_inv
	not.l	%d1
blit16_no_inv:
	and.l	%d2,%d1			| bits to set black
	move.l	%d2,%d0
	not.l	%d0			| bits to keep from the framebuffer

	move.l	%d0,%d5
	swap	%d5
	lsr.w	#8,%d5
	and.b	(%a0),%d5
	move.l	%d1,%d4
	swap	%d4
	lsr.w	#8,%d4
	or.b	%d4,%d5
	move.b	%d5,(%a0)

	move.l	%d0,%d5
	swap	%d5
	and.b	1(%a0),%d5
	move.l	%d1,%d4
	swap	%d4
	or.b	%d4,%d5
	move.b	%d5,1(%a0)

	move.l	%d0,%d5
	lsr.l	#8,%d5
	and.b	2(%a0),%d5
	move.l	%d1,%d4
	lsr.l	#8,%d4
	or.b	%d4,%d5
	move.b	%d5,2(%a0)

	| d4 held shift and was clobbered; reload it for the next row
	move.l	48(%sp),%d4

blit16_next:
	adda.l	%d7,%a0
	subq.l	#1,%d6
	bne	blit16_row
#endif
blit16_done:
	movem.l	(%sp)+,%d2-%d7
	rts

| void fb_blit_glyph8_aligned_asm(uint8_t *dst, const uint8_t *rows,
|                                 uint32_t stride, uint32_t height, uint32_t mode)
| Byte-aligned 8px-wide glyph blitter for arbitrary height.
| mode: 0 = transparent (OR), 1 = inverted opaque, 2 = opaque (copy).
| void fb_blit_glyph6x12_asm(uint8_t *row_base, const uint8_t *glyph12,
|                            uint32_t stride, uint32_t x, uint32_t invert)
| Fast 6x12 opaque console glyph blitter. Uses 1-byte path when shift <= 2
| and 2-byte path when shift > 2 (never reads/writes past right edge).
	.globl	fb_blit_glyph6x12_asm
fb_blit_glyph6x12_asm:
	movem.l	%d2-%d6,-(%sp)
	movea.l	24(%sp),%a0		| row_base
	movea.l	28(%sp),%a1		| glyph12 (12 bytes, top 6 bits valid)
	move.l	32(%sp),%d6		| stride
	move.l	36(%sp),%d1		| x
	move.l	40(%sp),%d5		| invert (0 or 1)

	move.l	%d1,%d0
	lsr.l	#3,%d0
	adda.l	%d0,%a0			| dst = row_base + (x >> 3)
	andi.w	#7,%d1
	move.w	%d1,%d4			| d4 = shift (0..7)

	cmpi.w	#2,%d4
	bhi.s	g6_two_byte

	| 1-byte fast path (shift in 0..2: all 6 bits fit in byte 0)
	moveq	#0,%d2
	move.b	#0xFC,%d2
	lsr.b	%d4,%d2
	not.b	%d2			| d2.b = keep mask
	moveq	#11,%d1
	tst.l	%d5
	bne.s	g6_1b_inv
g6_1b_norm:
	move.b	(%a1)+,%d0
	lsr.b	%d4,%d0
	and.b	%d2,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d6,%a0
	dbra	%d1,g6_1b_norm
	bra.s	g6_done
g6_1b_inv:
	move.b	(%a1)+,%d0
	not.b	%d0
	andi.b	#0xFC,%d0
	lsr.b	%d4,%d0
	and.b	%d2,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d6,%a0
	dbra	%d1,g6_1b_inv
	bra.s	g6_done

g6_two_byte:
	| 2-byte path (shift in 3..7: 6 bits span byte 0 and byte 1)
	move.w	#0xFC00,%d2
	lsr.w	%d4,%d2
	not.w	%d2
#ifdef __mc68020__
	moveq	#11,%d1
	tst.l	%d5
	bne.s	g6_2b_inv
	.balignw	4, 0x4E71
g6_2b_norm:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.w	%d2,(%a0)
	or.w	%d0,(%a0)
	adda.l	%d6,%a0
	dbra	%d1,g6_2b_norm
	bra.s	g6_done
	.balignw	4, 0x4E71
g6_2b_inv:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	not.b	%d0
	andi.b	#0xFC,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.w	%d2,(%a0)
	or.w	%d0,(%a0)
	adda.l	%d6,%a0
	dbra	%d1,g6_2b_inv
#else
	move.b	%d2,%d3			| d3.b = keep_lo
	lsr.w	#8,%d2			| d2.b = keep_hi
	moveq	#11,%d1
	tst.l	%d5
	bne.s	g6_2b_inv
g6_2b_norm:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.b	%d3,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d0
	and.b	%d2,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d6,%a0
	dbra	%d1,g6_2b_norm
	bra.s	g6_done
g6_2b_inv:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	not.b	%d0
	andi.b	#0xFC,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.b	%d3,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d0
	and.b	%d2,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d6,%a0
	dbra	%d1,g6_2b_inv
#endif

g6_done:
	movem.l	(%sp)+,%d2-%d6
	rts

	.globl	fb_blit_glyph8_aligned_asm
fb_blit_glyph8_aligned_asm:
	move.l	%d2,-(%sp)
	movea.l	8(%sp),%a0		| dst
	movea.l	12(%sp),%a1		| rows
	move.l	16(%sp),%d1		| stride
	move.l	20(%sp),%d0		| height
	move.l	24(%sp),%d2		| mode
	tst.l	%d0
	beq.s	bg8_done
	subq.w	#1,%d0
	tst.l	%d2
	beq.s	bg8_trans
	cmpi.l	#1,%d2
	beq.s	bg8_inv
bg8_opaq:
	move.b	(%a1)+,(%a0)
	adda.l	%d1,%a0
	dbra	%d0,bg8_opaq
	bra.s	bg8_done
bg8_inv:
	move.b	(%a1)+,%d2
	not.b	%d2
	move.b	%d2,(%a0)
	adda.l	%d1,%a0
	dbra	%d0,bg8_inv
	bra.s	bg8_done
bg8_trans:
	move.b	(%a1)+,%d2
	or.b	%d2,(%a0)
	adda.l	%d1,%a0
	dbra	%d0,bg8_trans
bg8_done:
	move.l	(%sp)+,%d2
	rts

| void fb_blit_glyph8_shifted_asm(uint8_t *dst, uint32_t stride, const uint8_t *rows,
|                                 uint32_t height, uint32_t width, uint32_t shift,
|                                 uint32_t mode)
| Narrow shifted glyph blitter (row_bytes == 1, width <= 8, shift <= 7).
| Touches at most 2 bytes per scanline. mode: 0=trans, 1=invert, 2=opaque.
	.globl	fb_blit_glyph8_shifted_asm
fb_blit_glyph8_shifted_asm:
	movem.l	%d2-%d7,-(%sp)
	movea.l	28(%sp),%a0		| dst
	move.l	32(%sp),%d7		| stride
	movea.l	36(%sp),%a1		| rows (uint8_t *)
	move.l	40(%sp),%d6		| height
	move.l	44(%sp),%d5		| width (1..8)
	move.l	48(%sp),%d4		| shift (0..7)
	move.l	52(%sp),%d3		| mode
	tst.l	%d6
	beq	bg8s_done
	tst.l	%d5
	beq	bg8s_done

	| 16-bit mask in d2: ((0xFFFF << (16 - width)) >> shift)
	moveq	#16,%d0
	sub.l	%d5,%d0
	moveq	#-1,%d2
	lsl.w	%d0,%d2
	lsr.w	%d4,%d2			| d2.w = pixel mask

	subq.w	#1,%d6
	tst.l	%d3
	bne.s	bg8s_opaq_prep

#ifdef __mc68020__
	| Transparent (OR ink bits) — 68020 single unaligned 16-bit RMW
	.balignw	4, 0x4E71
bg8s_trans:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.w	%d2,%d0
	or.w	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,bg8s_trans
	bra.s	bg8s_done

bg8s_opaq_prep:
	move.w	%d2,%d5
	not.w	%d5			| d5.w = keep mask
	cmpi.l	#1,%d3
	beq.s	bg8s_inv

	| Opaque (mode 2)
	.balignw	4, 0x4E71
bg8s_opaq:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.w	%d2,%d0
	and.w	%d5,(%a0)
	or.w	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,bg8s_opaq
	bra.s	bg8s_done

	| Inverted opaque (mode 1)
	.balignw	4, 0x4E71
bg8s_inv:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	not.w	%d0
	and.w	%d2,%d0
	and.w	%d5,(%a0)
	or.w	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,bg8s_inv
#else
	| Transparent (OR ink bits)
bg8s_trans:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.w	%d2,%d0
	or.b	%d0,1(%a0)
	lsr.w	#8,%d0
	or.b	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,bg8s_trans
	bra.s	bg8s_done

bg8s_opaq_prep:
	move.w	%d2,%d5
	not.w	%d5			| d5.w = keep mask
	cmpi.l	#1,%d3
	beq.s	bg8s_inv

	| Opaque (mode 2)
bg8s_opaq:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	and.w	%d2,%d0
	and.b	%d5,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d0
	move.w	%d5,%d1
	lsr.w	#8,%d1
	and.b	%d1,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,bg8s_opaq
	bra.s	bg8s_done

	| Inverted opaque (mode 1)
bg8s_inv:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	lsr.w	%d4,%d0
	not.w	%d0
	and.w	%d2,%d0
	and.b	%d5,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d0
	move.w	%d5,%d1
	lsr.w	#8,%d1
	and.b	%d1,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,bg8s_inv
#endif

bg8s_done:
	movem.l	(%sp)+,%d2-%d7
	rts

| void fb_blit_glyph32_asm(uint8_t *dst, uint32_t stride, const uint32_t *rows,
|                          uint32_t height, uint32_t width, uint32_t shift,
|                          uint32_t mode)
| Wide glyph blitter (width <= 24, shift <= 7 -> touches at most 4 bytes).
| rows[r] holds glyph bits left-justified in bits 31..8.
| mode: 0 = transparent, 1 = inverted opaque, 2 = opaque.
	.globl	fb_blit_glyph32_asm
fb_blit_glyph32_asm:
	movem.l	%d2-%d7,-(%sp)
	movea.l	28(%sp),%a0		| dst
	move.l	32(%sp),%d7		| stride
	movea.l	36(%sp),%a1		| rows
	move.l	40(%sp),%d6		| height
	move.l	44(%sp),%d5		| width
	move.l	48(%sp),%d4		| shift
	move.l	52(%sp),%d3		| mode
	tst.l	%d6
	beq	blit32_done
	tst.l	%d5
	beq	blit32_done

	moveq	#32,%d0
	sub.l	%d5,%d0
	moveq	#-1,%d2
	lsl.l	%d0,%d2
	lsr.l	%d4,%d2			| d2 = pixel mask

#ifdef __mc68020__
	subq.w	#1,%d6
	tst.l	%d3
	bne.s	blit32_opaq_prep020

	.balignw	4, 0x4E71
blit32_trans020:
	move.l	(%a1)+,%d0
	lsr.l	%d4,%d0
	and.l	%d2,%d0
	or.l	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,blit32_trans020
	bra.s	blit32_done

blit32_opaq_prep020:
	move.l	%d2,%d5
	not.l	%d5			| d5 = keep mask
	cmpi.l	#1,%d3
	beq.s	blit32_inv020

	.balignw	4, 0x4E71
blit32_opaq020:
	move.l	(%a1)+,%d0
	lsr.l	%d4,%d0
	and.l	%d2,%d0
	and.l	%d5,(%a0)
	or.l	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,blit32_opaq020
	bra.s	blit32_done

	.balignw	4, 0x4E71
blit32_inv020:
	move.l	(%a1)+,%d0
	lsr.l	%d4,%d0
	not.l	%d0
	and.l	%d2,%d0
	and.l	%d5,(%a0)
	or.l	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,blit32_inv020
#else
blit32_row:
	move.l	(%a1)+,%d0
	lsr.l	%d4,%d0			| d0 = shifted glyph

	tst.l	%d3
	bne.s	blit32_opaque

	and.l	%d2,%d0
	move.l	%d0,%d1
	or.b	%d1,3(%a0)
	lsr.l	#8,%d1
	or.b	%d1,2(%a0)
	lsr.l	#8,%d1
	or.b	%d1,1(%a0)
	lsr.l	#8,%d1
	or.b	%d1,(%a0)
	bra.s	blit32_next

blit32_opaque:
	move.l	%d0,%d1
	cmpi.l	#1,%d3
	bne.s	blit32_no_inv
	not.l	%d1
blit32_no_inv:
	and.l	%d2,%d1			| ink bits
	move.l	%d2,%d0
	not.l	%d0			| keep mask

	move.b	3(%a0),%d5
	and.b	%d0,%d5
	or.b	%d1,%d5
	move.b	%d5,3(%a0)

	lsr.l	#8,%d0
	lsr.l	#8,%d1
	move.b	2(%a0),%d5
	and.b	%d0,%d5
	or.b	%d1,%d5
	move.b	%d5,2(%a0)

	lsr.l	#8,%d0
	lsr.l	#8,%d1
	move.b	1(%a0),%d5
	and.b	%d0,%d5
	or.b	%d1,%d5
	move.b	%d5,1(%a0)

	lsr.l	#8,%d0
	lsr.l	#8,%d1
	move.b	(%a0),%d5
	and.b	%d0,%d5
	or.b	%d1,%d5
	move.b	%d5,(%a0)

blit32_next:
	adda.l	%d7,%a0
	subq.l	#1,%d6
	bne	blit32_row
#endif
blit32_done:
	movem.l	(%sp)+,%d2-%d7
	rts

| void fb_fill_pat_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
|                           uint32_t w, uint32_t h, const uint8_t *pat8)
| Caller has clipped rect to framebuffer. Uses aligned 32-bit stores for speed.
	.globl	fb_fill_pat_rect_asm
fb_fill_pat_rect_asm:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	movea.l	40(%sp),%a2		| base
	move.l	44(%sp),%d7		| stride
	move.l	48(%sp),%d5		| x
	move.l	52(%sp),%d6		| y
	move.l	56(%sp),%d3		| w
	move.l	60(%sp),%d4		| h
	movea.l	64(%sp),%a4		| pat8
	tst.l	%d4
	beq	fpat_done
	tst.l	%d3
	beq	fpat_done
	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2			| row base

	| Precompute byte offsets and edge masks once for all rows
	| a3 = first_off, d2.w = nmid (full bytes), d5/d3 reused for masks
	move.l	%d5,%d0			| x
	move.l	%d0,%d1
	add.l	%d3,%d1			| x1 = x + w
	move.l	%d0,%d2
	lsr.l	#3,%d2
	adda.l	%d2,%a2			| a2 = &row[x >> 3]
	move.l	%d1,%d2
	subq.l	#1,%d2
	lsr.l	#3,%d2			| bx1 = (x1 - 1) >> 3
	move.l	%d0,%a3
	move.l	%a3,%d3
	lsr.l	#3,%d3			| bx0 = x >> 3
	sub.l	%d3,%d2			| d2 = bx1 - bx0 (0 if single byte)

	| Head mask in d5 (0xFF if x aligned)
	moveq	#-1,%d5
	andi.w	#7,%d0
	lsr.b	%d0,%d5
	| Tail mask in d3 (0xFF if x1 aligned)
	moveq	#-1,%d3
	andi.w	#7,%d1
	beq.s	fpat_tail_full
	moveq	#8,%d0
	sub.w	%d1,%d0
	lsl.b	%d0,%d3
fpat_tail_full:
	tst.l	%d2
	bne.s	fpat_multi_setup
	and.b	%d3,%d5			| combined single-byte mask in d5
	move.b	%d5,%d3
	not.b	%d3			| keep mask in d3
fpat_single_row:
	move.l	%d6,%d0
	andi.w	#7,%d0
	move.b	(%a4,%d0.w),%d1
	and.b	%d5,%d1
	move.b	(%a2),%d0
	and.b	%d3,%d0
	or.b	%d1,%d0
	move.b	%d0,(%a2)
	adda.l	%d7,%a2
	addq.l	#1,%d6
	subq.l	#1,%d4
	bne.s	fpat_single_row
	bra	fpat_done

fpat_multi_setup:
	| d5.b = head mask, d3.b = tail mask, d2.l = bx1 - bx0 (>= 1)
	movea.l	%d2,%a3			| save span offset in a3
fpat_row:
	movea.l	%a2,%a0
	move.l	%a3,%d2			| d2 = bx1 - bx0
	move.l	%d6,%d0
	andi.w	#7,%d0
	moveq	#0,%d1
	move.b	(%a4,%d0.w),%d1		| pattern byte
	move.l	%d1,%d0
	lsl.w	#8,%d0
	or.w	%d0,%d1
	move.l	%d1,%d0
	swap	%d0
	or.l	%d0,%d1			| d1 = pat repeated 4x

	| Leading byte
	cmpi.b	#0xFF,%d5
	beq.s	fpat_no_head
	move.b	%d5,%d0
	not.b	%d0
	and.b	(%a0),%d0
	move.b	%d1,%d2
	and.b	%d5,%d2
	or.b	%d2,%d0
	move.b	%d0,(%a0)+
	move.l	%a3,%d2
	subq.l	#1,%d2
fpat_no_head:
	| If tail mask != 0xFF, last byte is partial; otherwise include it in mid
	cmpi.b	#0xFF,%d3
	bne.s	fpat_mid_go
	addq.l	#1,%d2
fpat_mid_go:
	tst.l	%d2
	ble.s	fpat_do_tail
	move.l	%a0,%d0
	btst	#0,%d0
	beq.s	fpat_mid_even
	move.b	%d1,(%a0)+
	subq.l	#1,%d2
	beq.s	fpat_do_tail
fpat_mid_even:
	move.l	%d2,%d0
	lsr.l	#2,%d0
	beq.s	fpat_mid_rem
	subq.w	#1,%d0
fpat_mid_long:
	move.l	%d1,(%a0)+
	dbra	%d0,fpat_mid_long
fpat_mid_rem:
	andi.w	#3,%d2
	beq.s	fpat_do_tail
	subq.w	#1,%d2
fpat_mid_byte:
	move.b	%d1,(%a0)+
	dbra	%d2,fpat_mid_byte

fpat_do_tail:
	cmpi.b	#0xFF,%d3
	beq.s	fpat_next
	move.b	%d3,%d0
	not.b	%d0
	and.b	(%a0),%d0
	and.b	%d3,%d1
	or.b	%d1,%d0
	move.b	%d0,(%a0)

fpat_next:
	adda.l	%d7,%a2
	addq.l	#1,%d6
	subq.l	#1,%d4
	bne	fpat_row

fpat_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts

| void fb_fill_pat32_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
|                             uint32_t w, uint32_t h, const uint32_t *rows, uint32_t y_mask)
| Caller has clipped rect to framebuffer. Supports 8x8, 16x16, and 32x32 patterns
| pre-tiled to 32-bit rows at full 32-bit move.l speed, screen-aligned to (0,0).
	.globl	fb_fill_pat32_rect_asm
fb_fill_pat32_rect_asm:
	movem.l	%d2-%d7/%a2-%a5,-(%sp)
	movea.l	44(%sp),%a2		| base
	move.l	48(%sp),%d7		| stride
	move.l	52(%sp),%d5		| x
	move.l	56(%sp),%d6		| y
	move.l	60(%sp),%d3		| w
	move.l	64(%sp),%d4		| h
	movea.l	68(%sp),%a4		| rows (const uint32_t *)
	movea.l	72(%sp),%a5		| y_mask (7, 15, or 31)
	tst.l	%d4
	beq	fpat32_done
	tst.l	%d3
	beq	fpat32_done
	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2			| row base

	move.l	%d5,%d0			| x
	move.l	%d0,%d1
	add.l	%d3,%d1			| x1 = x + w
	move.l	%d0,%d2
	lsr.l	#3,%d2			| bx0 = x >> 3
	adda.l	%d2,%a2			| a2 = &row[bx0]
	move.l	%d2,%d3
	andi.l	#3,%d3
	lsl.l	#3,%d3
	movea.l	%d3,%a1			| a1 = (bx0 & 3) * 8 (initial rol count)

	move.l	%d1,%d3
	subq.l	#1,%d3
	lsr.l	#3,%d3			| bx1 = (x1 - 1) >> 3
	sub.l	%d2,%d3			| d3 = bx1 - bx0
	move.l	%d3,%d2			| d2 = bx1 - bx0

	| Head mask in d5 (0xFF if x aligned)
	moveq	#-1,%d5
	andi.w	#7,%d0
	lsr.b	%d0,%d5
	| Tail mask in d3 (0xFF if x1 aligned)
	moveq	#-1,%d3
	andi.w	#7,%d1
	beq.s	fpat32_tail_full
	moveq	#8,%d0
	sub.w	%d1,%d0
	lsl.b	%d0,%d3
fpat32_tail_full:
	tst.l	%d2
	bne.s	fpat32_multi_setup
	and.b	%d3,%d5			| combined single-byte mask in d5
	move.b	%d5,%d3
	not.b	%d3			| keep mask in d3
fpat32_single_row:
	move.l	%d6,%d0
	move.l	%a5,%d2
	and.l	%d2,%d0
	lsl.w	#2,%d0
	move.l	(%a4,%d0.w),%d1
	move.l	%a1,%d0
	rol.l	%d0,%d1
	rol.l	#8,%d1
	and.b	%d5,%d1
	move.b	(%a2),%d0
	and.b	%d3,%d0
	or.b	%d1,%d0
	move.b	%d0,(%a2)
	adda.l	%d7,%a2
	addq.l	#1,%d6
	subq.l	#1,%d4
	bne.s	fpat32_single_row
	bra	fpat32_done

fpat32_multi_setup:
	movea.l	%d2,%a3			| save span offset (bx1 - bx0) in a3
fpat32_row:
	movea.l	%a2,%a0
	move.l	%d6,%d0
	move.l	%a5,%d2
	and.l	%d2,%d0
	lsl.w	#2,%d0
	move.l	(%a4,%d0.w),%d1		| 32-bit screen-aligned row
	move.l	%a1,%d0
	rol.l	%d0,%d1			| MSB byte aligned to bx0
	move.l	%a3,%d2			| d2 = bx1 - bx0

	| Leading partial byte
	cmpi.b	#0xFF,%d5
	beq.s	fpat32_no_head
	rol.l	#8,%d1			| byte for bx0 -> d1.b; next byte -> MSB
	move.b	%d5,%d0
	not.b	%d0
	and.b	(%a0),%d0
	move.b	%d1,%d2
	and.b	%d5,%d2
	or.b	%d2,%d0
	move.b	%d0,(%a0)+
	move.l	%a3,%d2
	subq.l	#1,%d2
fpat32_no_head:
	cmpi.b	#0xFF,%d3
	bne.s	fpat32_mid_go
	addq.l	#1,%d2
fpat32_mid_go:
	tst.l	%d2
	ble.s	fpat32_do_tail
	move.l	%a0,%d0
	btst	#0,%d0
	beq.s	fpat32_mid_even
	rol.l	#8,%d1
	move.b	%d1,(%a0)+
	subq.l	#1,%d2
	beq.s	fpat32_do_tail
fpat32_mid_even:
	move.l	%d2,%d0
	lsr.l	#2,%d0
	beq.s	fpat32_mid_rem
	subq.w	#1,%d0
fpat32_mid_long:
	move.l	%d1,(%a0)+
	dbra	%d0,fpat32_mid_long
fpat32_mid_rem:
	andi.w	#3,%d2
	beq.s	fpat32_do_tail
	subq.w	#1,%d2
fpat32_mid_byte:
	rol.l	#8,%d1
	move.b	%d1,(%a0)+
	dbra	%d2,fpat32_mid_byte

fpat32_do_tail:
	cmpi.b	#0xFF,%d3
	beq.s	fpat32_next
	rol.l	#8,%d1
	move.b	%d3,%d0
	not.b	%d0
	and.b	(%a0),%d0
	and.b	%d3,%d1
	or.b	%d1,%d0
	move.b	%d0,(%a0)

fpat32_next:
	adda.l	%d7,%a2
	addq.l	#1,%d6
	subq.l	#1,%d4
	bne	fpat32_row

fpat32_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a5
	rts

| void fb_dim_rect_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
|                      uint32_t w, uint32_t h, const uint8_t *pat8)
| ORs the 8-row repeating pattern into [x, x+w) using 32-bit aligned or.l.
	.globl	fb_dim_rect_asm
fb_dim_rect_asm:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	movea.l	40(%sp),%a2		| base
	move.l	44(%sp),%d7		| stride
	move.l	48(%sp),%d5		| x
	move.l	52(%sp),%d6		| y
	move.l	56(%sp),%d3		| w
	move.l	60(%sp),%d4		| h
	movea.l	64(%sp),%a4		| pat8
	tst.l	%d4
	beq	fdim_done
	tst.l	%d3
	beq	fdim_done
	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2

	move.l	%d5,%d0			| x
	move.l	%d0,%d1
	add.l	%d3,%d1			| x1
	move.l	%d0,%d2
	lsr.l	#3,%d2
	adda.l	%d2,%a2			| &row[bx0]
	move.l	%d1,%d2
	subq.l	#1,%d2
	lsr.l	#3,%d2
	move.l	%d0,%d3
	lsr.l	#3,%d3
	sub.l	%d3,%d2			| bx1 - bx0

	moveq	#-1,%d5
	andi.w	#7,%d0
	lsr.b	%d0,%d5			| head mask
	moveq	#-1,%d3
	andi.w	#7,%d1
	beq.s	fdim_tail_full
	moveq	#8,%d0
	sub.w	%d1,%d0
	lsl.b	%d0,%d3			| tail mask
fdim_tail_full:
	tst.l	%d2
	bne.s	fdim_multi_setup
	and.b	%d3,%d5
fdim_single_row:
	move.l	%d6,%d0
	andi.w	#7,%d0
	move.b	(%a4,%d0.w),%d1
	and.b	%d5,%d1
	or.b	%d1,(%a2)
	adda.l	%d7,%a2
	addq.l	#1,%d6
	subq.l	#1,%d4
	bne.s	fdim_single_row
	bra	fdim_done

fdim_multi_setup:
	movea.l	%d2,%a3			| save bx1 - bx0
fdim_row:
	movea.l	%a2,%a0
	move.l	%a3,%d2
	move.l	%d6,%d0
	andi.w	#7,%d0
	moveq	#0,%d1
	move.b	(%a4,%d0.w),%d1
	move.l	%d1,%d0
	lsl.w	#8,%d0
	or.w	%d0,%d1
	move.l	%d1,%d0
	swap	%d0
	or.l	%d0,%d1			| d1 = pat repeated 4x

	cmpi.b	#0xFF,%d5
	beq.s	fdim_no_head
	move.b	%d1,%d0
	and.b	%d5,%d0
	or.b	%d0,(%a0)+
	subq.l	#1,%d2
fdim_no_head:
	cmpi.b	#0xFF,%d3
	bne.s	fdim_mid_go
	addq.l	#1,%d2
fdim_mid_go:
	tst.l	%d2
	ble.s	fdim_do_tail
	move.l	%a0,%d0
	btst	#0,%d0
	beq.s	fdim_mid_even
	or.b	%d1,(%a0)+
	subq.l	#1,%d2
	beq.s	fdim_do_tail
fdim_mid_even:
	move.l	%d2,%d0
	lsr.l	#2,%d0
	beq.s	fdim_mid_rem
	subq.w	#1,%d0
fdim_mid_long:
	or.l	%d1,(%a0)+
	dbra	%d0,fdim_mid_long
fdim_mid_rem:
	andi.w	#3,%d2
	beq.s	fdim_do_tail
	subq.w	#1,%d2
fdim_mid_byte:
	or.b	%d1,(%a0)+
	dbra	%d2,fdim_mid_byte

fdim_do_tail:
	cmpi.b	#0xFF,%d3
	beq.s	fdim_next
	and.b	%d3,%d1
	or.b	%d1,(%a0)

fdim_next:
	adda.l	%d7,%a2
	addq.l	#1,%d6
	subq.l	#1,%d4
	bne	fdim_row

fdim_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts

| void fb_copy_rect_asm(uint8_t *dst_base, const uint8_t *src_base, uint32_t stride,
|                       uint32_t x, uint32_t y_dst, uint32_t y_src,
|                       uint32_t w, uint32_t h, int32_t row_step)
| Same-x bit-masked rectangle copy using aligned 32-bit move.l for interior bytes.
	.globl	fb_copy_rect_asm
fb_copy_rect_asm:
	movem.l	%d2-%d7/%a2-%a5,-(%sp)
	movea.l	44(%sp),%a2		| dst_base
	movea.l	48(%sp),%a3		| src_base
	move.l	52(%sp),%d0		| stride
	move.l	56(%sp),%d5		| x
	move.l	60(%sp),%d1		| y_dst
	move.l	64(%sp),%d2		| y_src
	move.l	68(%sp),%d3		| w
	move.l	72(%sp),%d4		| h
	move.l	76(%sp),%d7		| row_step (+stride or -stride)
	tst.l	%d4
	beq	fcpy_done
	tst.l	%d3
	beq	fcpy_done

	mulu.w	%d0,%d1
	adda.l	%d1,%a2			| dst row 0
	mulu.w	%d0,%d2
	adda.l	%d2,%a3			| src row 0

	move.l	%d5,%d0			| x
	move.l	%d0,%d1
	add.l	%d3,%d1			| x1
	move.l	%d0,%d2
	lsr.l	#3,%d2
	adda.l	%d2,%a2			| &dst[bx0]
	adda.l	%d2,%a3			| &src[bx0]
	move.l	%d1,%d2
	subq.l	#1,%d2
	lsr.l	#3,%d2
	move.l	%d0,%d3
	lsr.l	#3,%d3
	sub.l	%d3,%d2			| bx1 - bx0

	moveq	#-1,%d5
	andi.w	#7,%d0
	lsr.b	%d0,%d5			| head mask
	moveq	#-1,%d3
	andi.w	#7,%d1
	beq.s	fcpy_tail_full
	moveq	#8,%d0
	sub.w	%d1,%d0
	lsl.b	%d0,%d3			| tail mask
fcpy_tail_full:
	tst.l	%d2
	bne.s	fcpy_multi_setup
	and.b	%d3,%d5
	move.b	%d5,%d3
	not.b	%d3
fcpy_single_row:
	move.b	(%a3),%d0
	and.b	%d5,%d0
	move.b	(%a2),%d1
	and.b	%d3,%d1
	or.b	%d1,%d0
	move.b	%d0,(%a2)
	adda.l	%d7,%a2
	adda.l	%d7,%a3
	subq.l	#1,%d4
	bne.s	fcpy_single_row
	bra	fcpy_done

fcpy_multi_setup:
	movea.l	%d2,%a4			| save bx1 - bx0
	move.b	%d5,%d6
	not.b	%d6			| d6.b = ~head_mask
fcpy_row:
	movea.l	%a2,%a0			| dst ptr
	movea.l	%a3,%a1			| src ptr
	move.l	%a4,%d2			| bx1 - bx0

	cmpi.b	#0xFF,%d5
	beq.s	fcpy_no_head
	move.b	(%a1)+,%d0
	and.b	%d5,%d0
	move.b	(%a0),%d1
	and.b	%d6,%d1
	or.b	%d1,%d0
	move.b	%d0,(%a0)+
	subq.l	#1,%d2
fcpy_no_head:
	cmpi.b	#0xFF,%d3
	bne.s	fcpy_mid_go
	addq.l	#1,%d2
fcpy_mid_go:
	tst.l	%d2
	ble.s	fcpy_do_tail
#ifdef __mc68020__
	cmpi.l	#4,%d2
	bcs.s	fcpy_mid_rem
	move.l	%a0,%d0
	andi.l	#3,%d0
	beq.s	fcpy_mid_even
	neg.l	%d0
	addq.l	#4,%d0
	sub.l	%d0,%d2
	subq.w	#1,%d0
fcpy_mid_a4:
	move.b	(%a1)+,(%a0)+
	dbra	%d0,fcpy_mid_a4
#else
	move.l	%a0,%d0
	btst	#0,%d0
	beq.s	fcpy_mid_even
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d2
	beq.s	fcpy_do_tail
#endif
fcpy_mid_even:
	move.l	%d2,%d0
	lsr.l	#2,%d0			| total aligned longwords
	beq.s	fcpy_mid_rem
	move.l	%d0,%d1
	lsr.l	#2,%d1			| groups of four longwords (16 bytes)
	beq.s	fcpy_mid_rem_longs
	subq.w	#1,%d1
#ifdef __mc68020__
	.balignw	4, 0x4E71
#endif
fcpy_mid_16:
	move.l	(%a1)+,(%a0)+
	move.l	(%a1)+,(%a0)+
	move.l	(%a1)+,(%a0)+
	move.l	(%a1)+,(%a0)+
	dbra	%d1,fcpy_mid_16
fcpy_mid_rem_longs:
	andi.w	#3,%d0
	beq.s	fcpy_mid_rem
	subq.w	#1,%d0
fcpy_mid_long:
	move.l	(%a1)+,(%a0)+
	dbra	%d0,fcpy_mid_long
fcpy_mid_rem:
	andi.w	#3,%d2
	beq.s	fcpy_do_tail
	subq.w	#1,%d2
fcpy_mid_byte:
	move.b	(%a1)+,(%a0)+
	dbra	%d2,fcpy_mid_byte

fcpy_do_tail:
	cmpi.b	#0xFF,%d3
	beq.s	fcpy_next
	move.b	(%a1),%d0
	and.b	%d3,%d0
	move.b	%d3,%d1
	not.b	%d1
	and.b	(%a0),%d1
	or.b	%d1,%d0
	move.b	%d0,(%a0)

fcpy_next:
	adda.l	%d7,%a2
	adda.l	%d7,%a3
	subq.l	#1,%d4
	bne	fcpy_row

fcpy_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a5
	rts

| void fb_bitblt_asm(const fb_bitblt_req_t *req)
| 1-bit rectangle blit with arbitrary src/dst x and COPY/OR/XOR/AND/BIC.
| void fb_bitblt_asm(const fb_bitblt_req_t *req)
| 1-bit rectangle blit with arbitrary src/dst x and COPY/OR/XOR/AND/BIC.
| Precomputes head/tail masks and bit shift once before the row loop.
| Request layout (see crisp.h):
|   0 dst, 4 src, 8 dst_stride, 10 src_stride,
|   12 dx, 14 dy, 16 sx, 18 sy, 20 w, 22 h, 24 mode
	.globl	fb_bitblt_asm
fb_bitblt_asm:
	movem.l	%d2-%d7/%a2-%a5,-(%sp)
	movea.l	44(%sp),%a5		| req
	movea.l	(%a5),%a2		| dst base
	movea.l	4(%a5),%a3		| src base
	moveq	#0,%d6
	move.w	8(%a5),%d6		| dst_stride
	moveq	#0,%d7
	move.w	10(%a5),%d7		| src_stride
	movea.l	%d7,%a4			| save src_stride in a4
	move.w	22(%a5),%d5		| h
	ble	bblt_done
	move.w	20(%a5),%d1		| w
	ble	bblt_done

	move.w	14(%a5),%d0		| dy
	mulu.w	%d6,%d0
	adda.l	%d0,%a2			| dst row 0
	move.w	18(%a5),%d0		| sy
	mulu.w	%d7,%d0
	adda.l	%d0,%a3			| src row 0

	| Compute bx0, nbytes = bx1 - bx0 + 1, head_mask, tail_mask
	move.w	12(%a5),%d0		| dx
	move.w	%d0,%d2
	lsr.w	#3,%d2			| bx0
	adda.w	%d2,%a2			| &dst_row0[bx0]

	move.w	%d0,%d3
	add.w	%d1,%d3			| x1 = dx + w
	move.w	%d3,%d4
	subq.w	#1,%d4
	lsr.w	#3,%d4			| bx1
	sub.w	%d2,%d4			| span = bx1 - bx0 (>= 0)

	moveq	#-1,%d2
	move.w	%d0,%d1
	andi.w	#7,%d1
	lsr.b	%d1,%d2			| d2.b = head_mask

	moveq	#-1,%d7
	andi.w	#7,%d3
	beq.s	bblt_tail_ff
	moveq	#8,%d1
	sub.w	%d3,%d1
	lsl.b	%d1,%d7			| d7.b = tail_mask
bblt_tail_ff:
	tst.w	%d4
	bne.s	bblt_masks_ok
	and.b	%d7,%d2			| single byte: combine head & tail mask
bblt_masks_ok:
	| Pack head_mask (low byte) and tail_mask (next byte) into d7.w:
	| d7 = (tail_mask << 8) | head_mask
	lsl.w	#8,%d7
	move.b	%d2,%d7

	| src_x0 = sx - (dx & 7); shift = src_x0 & 7; sbyte0 = src_x0 >> 3 (signed)
	move.w	%d0,%d1
	andi.w	#7,%d1
	move.w	16(%a5),%d2		| sx
	sub.w	%d1,%d2			| src_x0 (signed)
	move.w	%d2,%d3
	andi.w	#7,%d3			| shift (0..7)
	asr.w	#3,%d2			| sbyte0 (signed)

	| Save local frame on stack (16 bytes):
	|   0(%sp).w  = span (bx1 - bx0)
	|   2(%sp).w  = shift (0..7)
	|   4(%sp).w  = sbyte0 (signed)
	|   6(%sp).w  = mode
	|   8(%sp).w  = src_stride
	|  10(%sp).w  = masks (hi=tail, lo=head)
	|  12(%sp).l  = dst_stride
	subq.l	#8,%sp
	subq.l	#8,%sp
	move.w	%d4,0(%sp)
	move.w	%d3,2(%sp)
	move.w	%d2,4(%sp)
	move.w	24(%a5),6(%sp)
	move.w	10(%a5),8(%sp)
	move.w	%d7,10(%sp)
	move.l	%d6,12(%sp)

	| Fast path: mode == COPY (0) and shift == 0 and sbyte0 >= 0
	tst.w	6(%sp)
	bne	bblt_gen_entry
	tst.w	%d3
	bne	bblt_copy_shift
	tst.w	%d2
	bmi	bblt_gen_entry

	| --- Aligned COPY fast path (shift == 0, sbyte0 >= 0) ---
	adda.w	%d2,%a3			| &src_row0[sbyte0]
	move.w	%d4,%d1			| span
	move.b	%d7,%d2			| head_mask
	move.b	%d2,%d3
	not.b	%d3			| ~head_mask
	lsr.w	#8,%d7			| d7.b = tail_mask
	move.b	%d7,%d6
	not.b	%d6			| ~tail_mask
	subq.w	#1,%d5			| h - 1 for dbra
	tst.w	%d1
	bne.s	bblt_ac_multi
bblt_ac_single:
	move.b	(%a3),%d0
	and.b	%d2,%d0
	move.b	(%a2),%d4
	and.b	%d3,%d4
	or.b	%d4,%d0
	move.b	%d0,(%a2)
	adda.l	12(%sp),%a2
	adda.l	%a4,%a3
	dbra	%d5,bblt_ac_single
	bra	bblt_pop_done

bblt_ac_multi:
	| d1 = span (>= 1). Interior count = span - 1.
	subq.w	#1,%d1
bblt_ac_row:
	movea.l	%a2,%a0
	movea.l	%a3,%a1
	| Head byte
	move.b	(%a1)+,%d0
	and.b	%d2,%d0
	move.b	(%a0),%d4
	and.b	%d3,%d4
	or.b	%d4,%d0
	move.b	%d0,(%a0)+
	| Interior full bytes (32-bit move.l when aligned, or unconditionally on 68020)
	move.w	%d1,%d4
	beq.s	bblt_ac_tail
	cmpi.w	#4,%d4
	bcs.s	bblt_ac_mid_b
#ifndef __mc68020__
	move.l	%a0,%d0
	move.l	%a1,%d4
	eor.l	%d4,%d0
	move.w	%d1,%d4
	btst	#0,%d0
	bne.s	bblt_ac_mid_b
#endif
	move.l	%a0,%d0
	btst	#0,%d0
	beq.s	bblt_ac_even
	move.b	(%a1)+,(%a0)+
	subq.w	#1,%d4
bblt_ac_even:
	move.w	%d4,%d0
	lsr.w	#2,%d0
	beq.s	bblt_ac_rem
	subq.w	#1,%d0
bblt_ac_mid_l:
	move.l	(%a1)+,(%a0)+
	dbra	%d0,bblt_ac_mid_l
bblt_ac_rem:
	andi.w	#3,%d4
	beq.s	bblt_ac_tail
bblt_ac_mid_b:
	subq.w	#1,%d4
bblt_ac_mid:
	move.b	(%a1)+,(%a0)+
	dbra	%d4,bblt_ac_mid
bblt_ac_tail:
	move.b	(%a1),%d0
	and.b	%d7,%d0
	move.b	(%a0),%d4
	and.b	%d6,%d4
	or.b	%d4,%d0
	move.b	%d0,(%a0)
	adda.l	12(%sp),%a2
	adda.l	%a4,%a3
	dbra	%d5,bblt_ac_row
	bra	bblt_pop_done

	| --- Shifted COPY fast path (mode == 0, shift != 0) ---
bblt_copy_shift:
	| Use general path if single-byte, sbyte0 < 0, or last read reaches src_stride
	tst.w	%d4
	beq	bblt_gen_entry
	tst.w	%d2
	bmi	bblt_gen_entry
	move.w	%d2,%d0
	add.w	%d4,%d0
	addq.w	#1,%d0
	cmp.w	8(%sp),%d0
	bge	bblt_gen_entry

	adda.w	%d2,%a3			| &src_row0[sbyte0]
	move.w	%d3,%d6			| shift (1..7)
	move.b	%d7,%d2			| head_mask
	lsr.w	#8,%d7			| d7.b = tail_mask
	subq.w	#1,%d5			| h - 1
bblt_cs_row:
	movea.l	%a2,%a0
	movea.l	%a3,%a1
	| Head byte
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1),%d0
	lsl.w	%d6,%d0
	lsr.w	#8,%d0
	and.b	%d2,%d0
	move.b	%d2,%d1
	not.b	%d1
	and.b	(%a0),%d1
	or.b	%d1,%d0
	move.b	%d0,(%a0)+
	| Interior full bytes (span - 1): cache prev byte in d1 (1 read/byte)
	move.w	0(%sp),%d4
	subq.w	#1,%d4
	beq.s	bblt_cs_tail
	subq.w	#1,%d4
	move.b	(%a1)+,%d1
bblt_cs_mid:
	move.w	%d1,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d1
	move.b	%d1,%d0
	lsl.w	%d6,%d0
	lsr.w	#8,%d0
	move.b	%d0,(%a0)+
	dbra	%d4,bblt_cs_mid
	subq.l	#1,%a1			| point a1 at last read byte for tail
bblt_cs_tail:
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1),%d0
	lsl.w	%d6,%d0
	lsr.w	#8,%d0
	and.b	%d7,%d0
	move.b	%d7,%d1
	not.b	%d1
	and.b	(%a0),%d1
	or.b	%d1,%d0
	move.b	%d0,(%a0)
	adda.l	12(%sp),%a2
	adda.l	%a4,%a3
	dbra	%d5,bblt_cs_row
	bra	bblt_pop_done

	| --- General path (all modes, edge cases, negative sbyte0) ---
bblt_gen_entry:
	move.w	2(%sp),%d6		| shift (0..7)
	subq.w	#1,%d5			| h - 1
bblt_gen_row:
	movea.l	%a2,%a0			| dst ptr
	move.w	4(%sp),%d2		| cur sbyte (signed)
	move.w	0(%sp),%d4		| span (bytes remaining after this)
	moveq	#0,%d1			| byte index = 0
bblt_gen_byte:
	| Determine mask in d7.b
	tst.w	%d1
	bne.s	bblt_gn_not_head
	move.b	11(%sp),%d7		| head_mask (low byte of 10(%sp))
	bra.s	bblt_gn_got_mask
bblt_gn_not_head:
	tst.w	%d4
	bne.s	bblt_gn_full_mask
	move.b	10(%sp),%d7		| tail_mask (high byte of 10(%sp))
	bra.s	bblt_gn_got_mask
bblt_gn_full_mask:
	moveq	#-1,%d7
bblt_gn_got_mask:
	| Extract 8 source bits for this dest byte into d3.b
	moveq	#0,%d3
	tst.w	%d2
	bmi.s	bblt_gn_hi0
	cmp.w	8(%sp),%d2
	bge.s	bblt_gn_hi0
	move.b	(%a3,%d2.w),%d3
bblt_gn_hi0:
	tst.w	%d6
	beq.s	bblt_gn_got_src
	lsl.w	#8,%d3
	move.w	%d2,%d0
	addq.w	#1,%d0
	bmi.s	bblt_gn_lo0
	cmp.w	8(%sp),%d0
	bge.s	bblt_gn_lo0
	move.b	(%a3,%d0.w),%d3
bblt_gn_lo0:
	lsl.w	%d6,%d3
	lsr.w	#8,%d3
bblt_gn_got_src:
	move.b	(%a0),%d0		| dest byte
	tst.w	6(%sp)
	beq.s	bblt_gn_copy
	cmpi.w	#1,6(%sp)
	beq.s	bblt_gn_or
	cmpi.w	#2,6(%sp)
	beq.s	bblt_gn_xor
	cmpi.w	#3,6(%sp)
	beq.s	bblt_gn_and
	| BIC
	and.b	%d7,%d3
	not.b	%d3
	and.b	%d3,%d0
	bra.s	bblt_gn_store
bblt_gn_copy:
	and.b	%d7,%d3
	not.b	%d7
	and.b	%d7,%d0
	or.b	%d3,%d0
	bra.s	bblt_gn_store
bblt_gn_or:
	and.b	%d7,%d3
	or.b	%d3,%d0
	bra.s	bblt_gn_store
bblt_gn_xor:
	and.b	%d7,%d3
	eor.b	%d3,%d0
	bra.s	bblt_gn_store
bblt_gn_and:
	not.b	%d7
	or.b	%d7,%d3
	and.b	%d3,%d0
bblt_gn_store:
	move.b	%d0,(%a0)+
	addq.w	#1,%d2
	addq.w	#1,%d1
	subq.w	#1,%d4
	bge	bblt_gen_byte

	adda.l	12(%sp),%a2
	adda.l	%a4,%a3
	dbra	%d5,bblt_gen_row

bblt_pop_done:
	addq.l	#8,%sp
	addq.l	#8,%sp
bblt_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a5
	rts

| void fb_blit_icon16_asm(uint8_t *dst, uint32_t stride, const uint8_t *bits,
|                         const uint8_t *mask, uint32_t h, uint32_t shift)
| Single-pass 16px-wide masked (or solid) icon blitter. Caller has clipped.
	.globl	fb_blit_icon16_asm
fb_blit_icon16_asm:
	movem.l	%d2-%d7/%a2,-(%sp)
	movea.l	32(%sp),%a0		| dst
	move.l	36(%sp),%d7		| stride
	movea.l	40(%sp),%a1		| bits
	movea.l	44(%sp),%a2		| mask (NULL = solid copy)
	move.l	48(%sp),%d6		| h
	ble	ic16_done
	move.l	52(%sp),%d5		| shift (0..7)
	subq.w	#1,%d6			| h - 1 for dbra

	tst.w	%d5
	bne.s	ic16_shifted
	move.l	%a2,%d0
	bne.s	ic16_s0_mask
ic16_s0_copy:
	move.b	(%a1)+,(%a0)
	move.b	(%a1)+,1(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic16_s0_copy
	bra	ic16_done
ic16_s0_mask:
	move.b	(%a2)+,%d0
	not.b	%d0
	and.b	(%a0),%d0
	or.b	(%a1)+,%d0
	move.b	%d0,(%a0)
	move.b	(%a2)+,%d0
	not.b	%d0
	and.b	1(%a0),%d0
	or.b	(%a1)+,%d0
	move.b	%d0,1(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic16_s0_mask
	bra	ic16_done

ic16_shifted:
	moveq	#8,%d4
	sub.w	%d5,%d4			| d4 = 8 - shift (1..7)
	move.l	%a2,%d0
	bne.s	ic16_sh_mask
	| Solid (no mask): precompute ~mask = ~(0xFFFF << d4)
	move.l	#0x0000FFFF,%d3
	lsl.l	%d4,%d3
	not.l	%d3
ic16_sh_copy:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d0
	lsl.l	%d4,%d0
	move.l	%d3,%d1
	and.b	%d1,2(%a0)
	or.b	%d0,2(%a0)
	lsr.l	#8,%d1
	lsr.l	#8,%d0
	and.b	%d1,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d1
	lsr.w	#8,%d0
	and.b	%d1,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic16_sh_copy
	bra.s	ic16_done

ic16_sh_mask:
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d0
	lsl.l	%d4,%d0
	moveq	#0,%d1
	move.b	(%a2)+,%d1
	lsl.w	#8,%d1
	move.b	(%a2)+,%d1
	lsl.l	%d4,%d1
	not.l	%d1
	and.b	%d1,2(%a0)
	or.b	%d0,2(%a0)
	lsr.l	#8,%d1
	lsr.l	#8,%d0
	and.b	%d1,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d1
	lsr.w	#8,%d0
	and.b	%d1,(%a0)
	or.b	%d0,(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic16_sh_mask
ic16_done:
	movem.l	(%sp)+,%d2-%d7/%a2
	rts

| void fb_blit_icon32_asm(uint8_t *dst, uint32_t stride, const uint8_t *bits,
|                         const uint8_t *mask, uint32_t h, uint32_t shift)
| Single-pass 32px-wide masked (or solid) icon blitter. Caller has clipped.
	.globl	fb_blit_icon32_asm
fb_blit_icon32_asm:
	movem.l	%d2-%d7/%a2,-(%sp)
	movea.l	32(%sp),%a0		| dst
	move.l	36(%sp),%d7		| stride
	movea.l	40(%sp),%a1		| bits
	movea.l	44(%sp),%a2		| mask (NULL = solid copy)
	move.l	48(%sp),%d6		| h
	ble	ic32_done
	move.l	52(%sp),%d5		| shift (0..7)
	subq.w	#1,%d6			| h - 1 for dbra

	tst.w	%d5
	bne.s	ic32_shifted
	move.l	%a2,%d0
	bne.s	ic32_s0_mask
ic32_s0_copy:
	move.b	(%a1)+,(%a0)
	move.b	(%a1)+,1(%a0)
	move.b	(%a1)+,2(%a0)
	move.b	(%a1)+,3(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic32_s0_copy
	bra	ic32_done
ic32_s0_mask:
	move.b	(%a2)+,%d0
	not.b	%d0
	and.b	(%a0),%d0
	or.b	(%a1)+,%d0
	move.b	%d0,(%a0)
	move.b	(%a2)+,%d0
	not.b	%d0
	and.b	1(%a0),%d0
	or.b	(%a1)+,%d0
	move.b	%d0,1(%a0)
	move.b	(%a2)+,%d0
	not.b	%d0
	and.b	2(%a0),%d0
	or.b	(%a1)+,%d0
	move.b	%d0,2(%a0)
	move.b	(%a2)+,%d0
	not.b	%d0
	and.b	3(%a0),%d0
	or.b	(%a1)+,%d0
	move.b	%d0,3(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic32_s0_mask
	bra	ic32_done

ic32_shifted:
	moveq	#8,%d4
	sub.w	%d5,%d4			| d4 = 8 - shift (1..7)
	move.l	%a2,%d0
	bne.s	ic32_sh_mask
	move.l	#0x0000FFFF,%d3
	lsl.l	%d4,%d3
	not.l	%d3
ic32_sh_copy:
	| Left 16px -> dst[0..2]
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d0
	lsl.l	%d4,%d0
	move.l	%d3,%d1
	and.b	%d1,2(%a0)
	or.b	%d0,2(%a0)
	lsr.l	#8,%d1
	lsr.l	#8,%d0
	and.b	%d1,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d1
	lsr.w	#8,%d0
	and.b	%d1,(%a0)
	or.b	%d0,(%a0)
	| Right 16px -> dst[2..4]
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d0
	lsl.l	%d4,%d0
	move.l	%d3,%d1
	and.b	%d1,4(%a0)
	or.b	%d0,4(%a0)
	lsr.l	#8,%d1
	lsr.l	#8,%d0
	and.b	%d1,3(%a0)
	or.b	%d0,3(%a0)
	lsr.w	#8,%d1
	lsr.w	#8,%d0
	and.b	%d1,2(%a0)
	or.b	%d0,2(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic32_sh_copy
	bra	ic32_done

ic32_sh_mask:
	| Left 16px -> dst[0..2]
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d0
	lsl.l	%d4,%d0
	moveq	#0,%d1
	move.b	(%a2)+,%d1
	lsl.w	#8,%d1
	move.b	(%a2)+,%d1
	lsl.l	%d4,%d1
	not.l	%d1
	and.b	%d1,2(%a0)
	or.b	%d0,2(%a0)
	lsr.l	#8,%d1
	lsr.l	#8,%d0
	and.b	%d1,1(%a0)
	or.b	%d0,1(%a0)
	lsr.w	#8,%d1
	lsr.w	#8,%d0
	and.b	%d1,(%a0)
	or.b	%d0,(%a0)
	| Right 16px -> dst[2..4]
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	lsl.w	#8,%d0
	move.b	(%a1)+,%d0
	lsl.l	%d4,%d0
	moveq	#0,%d1
	move.b	(%a2)+,%d1
	lsl.w	#8,%d1
	move.b	(%a2)+,%d1
	lsl.l	%d4,%d1
	not.l	%d1
	and.b	%d1,4(%a0)
	or.b	%d0,4(%a0)
	lsr.l	#8,%d1
	lsr.l	#8,%d0
	and.b	%d1,3(%a0)
	or.b	%d0,3(%a0)
	lsr.w	#8,%d1
	lsr.w	#8,%d0
	and.b	%d1,2(%a0)
	or.b	%d0,2(%a0)
	adda.l	%d7,%a0
	dbra	%d6,ic32_sh_mask
ic32_done:
	movem.l	(%sp)+,%d2-%d7/%a2
	rts

| void fb_xor_frame_asm(uint8_t *base, uint32_t stride, uint32_t x, uint32_t y,
|                       uint32_t w, uint32_t h)
| XORs only the 4 1px edges of (x, y, w, h) in a single call. Caller clipped.
	.globl	fb_xor_frame_asm
fb_xor_frame_asm:
	movem.l	%d2-%d7/%a2,-(%sp)
	movea.l	32(%sp),%a2		| base
	move.l	36(%sp),%d7		| stride
	move.l	40(%sp),%d5		| x
	move.l	44(%sp),%d6		| y
	move.l	48(%sp),%d3		| w
	move.l	52(%sp),%d4		| h
	tst.l	%d3
	ble	xfr_done
	tst.l	%d4
	ble	xfr_done

	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2			| row y

	| Top edge
	movea.l	%a2,%a0
	move.l	%d5,%d0
	move.l	%d3,%d1
	bsr	invr_span
	cmpi.l	#1,%d4
	ble.s	xfr_done

	| Bottom edge
	move.l	%d4,%d0
	subq.l	#1,%d0
	mulu.w	%d7,%d0
	lea	(%a2,%d0.l),%a0
	move.l	%d5,%d0
	move.l	%d3,%d1
	bsr	invr_span
	cmpi.l	#2,%d4
	ble.s	xfr_done

	| Left and right vertical edges (h - 2 rows)
	subq.l	#2,%d4
	subq.w	#1,%d4			| dbra count
	adda.l	%d7,%a2			| row y + 1

	move.l	%d5,%d0
	lsr.l	#3,%d0
	lea	(%a2,%d0.l),%a0		| left ptr
	move.w	%d5,%d0
	andi.w	#7,%d0
	moveq	#7,%d2
	sub.w	%d0,%d2
	moveq	#0,%d1
	bset	%d2,%d1			| left bit mask

	cmpi.l	#1,%d3
	ble.s	xfr_v1
	move.l	%d5,%d0
	add.l	%d3,%d0
	subq.l	#1,%d0			| rx = x + w - 1
	move.l	%d0,%d2
	lsr.l	#3,%d2
	lea	(%a2,%d2.l),%a1		| right ptr
	andi.w	#7,%d0
	moveq	#7,%d2
	sub.w	%d0,%d2
	moveq	#0,%d0
	bset	%d2,%d0			| right bit mask
xfr_v2:
	eor.b	%d1,(%a0)
	eor.b	%d0,(%a1)
	adda.l	%d7,%a0
	adda.l	%d7,%a1
	dbra	%d4,xfr_v2
	bra.s	xfr_done
xfr_v1:
	eor.b	%d1,(%a0)
	adda.l	%d7,%a0
	dbra	%d4,xfr_v1
xfr_done:
	movem.l	(%sp)+,%d2-%d7/%a2
	rts

| void fb_restore_frame_asm(uint8_t *dst_fb, const uint8_t *src_back,
|                           uint32_t stride, uint32_t x, uint32_t y,
|                           uint32_t w, uint32_t h)
| Restores ONLY the 4 1px edges of (x, y, w, h) from clean backbuffer to live fb.
	.globl	fb_restore_frame_asm
fb_restore_frame_asm:
	movem.l	%d2-%d7/%a2-%a5,-(%sp)
	movea.l	44(%sp),%a2		| dst_fb
	movea.l	48(%sp),%a3		| src_back
	move.l	52(%sp),%d7		| stride
	move.l	56(%sp),%d5		| x
	move.l	60(%sp),%d6		| y
	move.l	64(%sp),%d3		| w
	move.l	68(%sp),%d4		| h
	tst.l	%d3
	ble	rfr_done
	tst.l	%d4
	ble	rfr_done

	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2
	adda.l	%d0,%a3

	move.l	%d5,%d0
	lsr.l	#3,%d0			| bx0
	move.l	%d5,%d1
	add.l	%d3,%d1
	subq.l	#1,%d1
	lsr.l	#3,%d1			| bx1
	move.l	%d1,%d2
	sub.l	%d0,%d2			| span = bx1 - bx0
	adda.l	%d0,%a2
	adda.l	%d0,%a3

	| Top row bytes [bx0..bx1]
	movea.l	%a2,%a0
	movea.l	%a3,%a1
	move.w	%d2,%d0
rfr_top:
	move.b	(%a1)+,(%a0)+
	dbra	%d0,rfr_top
	cmpi.l	#1,%d4
	ble.s	rfr_done

	| Bottom row bytes [bx0..bx1]
	move.l	%d4,%d0
	subq.l	#1,%d0
	mulu.w	%d7,%d0
	lea	(%a2,%d0.l),%a0
	lea	(%a3,%d0.l),%a1
	move.w	%d2,%d0
rfr_bot:
	move.b	(%a1)+,(%a0)+
	dbra	%d0,rfr_bot
	cmpi.l	#2,%d4
	ble.s	rfr_done

	| Left and right vertical edge bytes (h - 2 rows)
	subq.l	#2,%d4
	subq.w	#1,%d4
	adda.l	%d7,%a2
	adda.l	%d7,%a3
	tst.w	%d2
	beq.s	rfr_v1
	lea	(%a2,%d2.w),%a4
	lea	(%a3,%d2.w),%a5
rfr_v2:
	move.b	(%a3),(%a2)
	move.b	(%a5),(%a4)
	adda.l	%d7,%a2
	adda.l	%d7,%a3
	adda.l	%d7,%a4
	adda.l	%d7,%a5
	dbra	%d4,rfr_v2
	bra.s	rfr_done
rfr_v1:
	move.b	(%a3),(%a2)
	adda.l	%d7,%a2
	adda.l	%d7,%a3
	dbra	%d4,rfr_v1
rfr_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a5
	rts


| void fb_blit_tile16_asm(uint8_t *dst, const uint8_t *src, uint32_t stride)
| Fast opaque 16x16 tile copy (src stride 2, dest byte-aligned). Caller clipped.
	.globl	fb_blit_tile16_asm
fb_blit_tile16_asm:
	movem.l	%d0-%d2/%a0-%a1,-(%sp)
	movea.l	24(%sp),%a0		| dst
	movea.l	28(%sp),%a1		| src
	move.l	32(%sp),%d0		| dst stride
	moveq	#15,%d1
tile16_row:
	move.b	(%a1)+,%d2
	move.b	%d2,(%a0)
	move.b	(%a1)+,%d2
	move.b	%d2,1(%a0)
	adda.l	%d0,%a0
	dbra	%d1,tile16_row
	movem.l	(%sp)+,%d0-%d2/%a0-%a1
	rts
