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
	.globl	fb_fill_rect_asm
fb_fill_rect_asm:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	movea.l	36(%sp),%a2
	move.l	40(%sp),%d7
	move.l	44(%sp),%d5
	move.l	48(%sp),%d6
	move.l	52(%sp),%d3
	move.l	56(%sp),%d4
	move.l	60(%sp),%d2		| pattern byte
	tst.l	%d4
	beq	fillr_done
	move.w	%d6,%d0
	mulu.w	%d7,%d0
	adda.l	%d0,%a2
	move.l	%d2,%a3			| pattern; fillr_span clobbers d2

fillr_row:
	movea.l	%a2,%a0
	move.l	%d5,%d0
	move.l	%d3,%d1
	bsr	fillr_span
	adda.l	%d7,%a2
	subq.l	#1,%d4
	bne.s	fillr_row
fillr_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts

| Fill bits [x, x+w) on scanline a0 with pattern in a3 (0 or 0xFF).
fillr_span:
	tst.l	%d1
	beq	fillr_span_done
	move.l	%d0,%d2
	add.l	%d1,%d0			| x1
	move.l	%d2,%d1
	lsr.l	#3,%d1
	lea	(%a0,%d1.l),%a1
	move.l	%d0,%d1
	subq.l	#1,%d1
	lsr.l	#3,%d1
	lea	(%a0,%d1.l),%a0

	cmpa.l	%a0,%a1
	bne.s	fillr_multi

	moveq	#-1,%d1
	move.w	%d2,%d2
	andi.w	#7,%d2
	lsr.b	%d2,%d1
	move.w	%d0,%d2
	andi.w	#7,%d2
	beq.s	fillr_one
	moveq	#8,%d0
	sub.w	%d2,%d0
	moveq	#-1,%d2
	lsl.b	%d0,%d2
	and.b	%d2,%d1
fillr_one:
	move.l	%a3,%d0
	tst.b	%d0
	beq.s	fillr_one_clear
	or.b	%d1,(%a1)
	rts
fillr_one_clear:
	not.b	%d1
	and.b	%d1,(%a1)
	rts

fillr_multi:
	move.w	%d2,%d1
	andi.w	#7,%d1
	beq.s	fillr_mid
	moveq	#-1,%d2
	lsr.b	%d1,%d2
	move.l	%a3,%d1
	tst.b	%d1
	beq.s	fillr_head_clear
	or.b	%d2,(%a1)+
	bra.s	fillr_mid
fillr_head_clear:
	not.b	%d2
	and.b	%d2,(%a1)+

fillr_mid:
	move.w	%d0,%d1
	andi.w	#7,%d1
	bne.s	fillr_mid_cnt
	addq.l	#1,%a0
fillr_mid_cnt:
	move.l	%a0,%d2
	sub.l	%a1,%d2
	ble.s	fillr_tail
	move.l	%a3,%d1
	tst.b	%d1
	beq.s	fillr_pat_ok
	moveq	#-1,%d1			| 0xFFFFFFFF
fillr_pat_ok:
	| Align to even address for 68000-safe longword store
	move.l	%a1,%d0
	btst	#0,%d0
	beq.s	fillr_mid_even
	move.b	%d1,(%a1)+
	subq.l	#1,%d2
	beq.s	fillr_mid_done_reload
fillr_mid_even:
	move.l	%d2,%d0
	lsr.l	#2,%d0
	beq.s	fillr_mid_rem
	subq.w	#1,%d0
fillr_mid_long:
	move.l	%d1,(%a1)+
	dbra	%d0,fillr_mid_long
fillr_mid_rem:
	andi.w	#3,%d2
	beq.s	fillr_mid_done_reload
	subq.w	#1,%d2
fillr_mid_byte:
	move.b	%d1,(%a1)+
	dbra	%d2,fillr_mid_byte
fillr_mid_done_reload:
	move.l	%d5,%d0
	add.l	%d3,%d0			| restore x1 for fillr_tail

fillr_tail:
	move.w	%d0,%d1
	andi.w	#7,%d1
	beq.s	fillr_span_done
	moveq	#8,%d2
	sub.w	%d1,%d2
	moveq	#-1,%d1
	lsl.b	%d2,%d1
	move.l	%a3,%d0
	tst.b	%d0
	beq.s	fillr_tail_clear
	or.b	%d1,(%a0)
	rts
fillr_tail_clear:
	not.b	%d1
	and.b	%d1,(%a0)
fillr_span_done:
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
	move.l	%a0,%d0
	btst	#0,%d0
	beq.s	fcpy_mid_even
	move.b	(%a1)+,(%a0)+
	subq.l	#1,%d2
	beq.s	fcpy_do_tail
fcpy_mid_even:
	move.l	%d2,%d0
	lsr.l	#2,%d0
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
| Request layout (see crisp.h):
|   0 dst, 4 src, 8 dst_stride, 10 src_stride,
|   12 dx, 14 dy, 16 sx, 18 sy, 20 w, 22 h, 24 mode
	.globl	fb_bitblt_asm
fb_bitblt_asm:
	movem.l	%d2-%d7/%a2-%a5,-(%sp)
	movea.l	44(%sp),%a5		| req
	movea.l	(%a5),%a2		| dst row
	movea.l	4(%a5),%a3		| src row
	moveq	#0,%d6
	move.w	8(%a5),%d6		| dst_stride
	moveq	#0,%d7
	move.w	10(%a5),%d7
	movea.l	%d7,%a4			| src_stride
	move.w	14(%a5),%d0		| dy
	mulu.w	%d6,%d0
	adda.l	%d0,%a2
	move.w	18(%a5),%d0		| sy
	mulu.w	%d7,%d0
	adda.l	%d0,%a3
	move.w	22(%a5),%d5		| h
	ble	bblt_done
	tst.w	20(%a5)
	ble	bblt_done

bblt_row:
	move.w	12(%a5),%d0		| dx
	move.w	%d0,%d1
	add.w	20(%a5),%d1		| dx + w
	movea.l	%a2,%a0
	move.w	%d0,%d2
	lsr.w	#3,%d2
	adda.w	%d2,%a0			| first dest byte

bblt_byte:
	cmp.w	%d1,%d0
	bge	bblt_next_row

	| Mask bits of this dest byte that lie in [dx, dx+w).
	moveq	#0,%d7
	move.w	%d0,%d2
bblt_mk:
	cmp.w	%d1,%d2
	bge.s	bblt_mkdone
	move.w	%d2,%d3
	andi.w	#7,%d3
	neg.w	%d3
	addq.w	#7,%d3			| 7 - (x & 7)
	bset	%d3,%d7
	addq.w	#1,%d2
	move.w	%d2,%d3
	andi.w	#7,%d3
	bne.s	bblt_mk
bblt_mkdone:

	| Extract 8 src bits that map onto this dest byte (pixels byte_x..+7).
	| src_x = sx + (byte_x - dx)
	move.w	%d0,%d2
	andi.w	#0xFFF8,%d2		| byte_x
	sub.w	12(%a5),%d2
	add.w	16(%a5),%d2		| src_x for dest byte start
	moveq	#0,%d3
	tst.w	%d2
	bmi.s	bblt_src_neg
	move.w	%d5,-(%sp)		| preserve row count
	move.w	%d2,%d4
	lsr.w	#3,%d4
	movea.l	%a3,%a1
	adda.w	%d4,%a1
	move.b	(%a1),%d3
	lsl.w	#8,%d3
	move.w	%d2,%d4
	andi.w	#7,%d4
	beq.s	bblt_src_shift
	| Fetch the next source byte only when a needed pixel lands in it.
	move.w	%d1,%d5
	subq.w	#1,%d5			| last dest x in the blit
	move.w	%d0,%d4
	ori.w	#7,%d4			| last x in this dest byte
	cmp.w	%d4,%d5
	ble.s	bblt_src_last
	move.w	%d4,%d5
bblt_src_last:
	move.w	%d0,%d4
	andi.w	#0xFFF8,%d4
	sub.w	%d4,%d5
	add.w	%d2,%d5			| last src x used by this dest byte
	move.w	%d2,%d4
	lsr.w	#3,%d4
	lsr.w	#3,%d5
	cmp.w	%d4,%d5
	ble.s	bblt_src_noshift2
	move.b	1(%a1),%d3
bblt_src_noshift2:
	move.w	%d2,%d4
	andi.w	#7,%d4
bblt_src_shift:
	lsl.w	%d4,%d3
	lsr.w	#8,%d3
	move.w	(%sp)+,%d5
	bra.s	bblt_got_src
bblt_src_neg:
	| Dest-byte start is left of the source origin; unused bits stay 0.
	move.b	(%a3),%d3
	neg.w	%d2
	lsr.w	%d2,%d3
bblt_got_src:

	move.b	(%a0),%d4		| dest byte
	move.w	24(%a5),%d2		| mode
	tst.w	%d2
	beq.s	bblt_copy
	cmpi.w	#1,%d2
	beq.s	bblt_or
	cmpi.w	#2,%d2
	beq.s	bblt_xor
	cmpi.w	#3,%d2
	beq.s	bblt_and
	and.b	%d7,%d3
	not.b	%d3
	and.b	%d3,%d4
	bra.s	bblt_store
bblt_copy:
	move.b	%d7,%d2
	not.b	%d2
	and.b	%d2,%d4
	and.b	%d7,%d3
	or.b	%d3,%d4
	bra.s	bblt_store
bblt_or:
	and.b	%d7,%d3
	or.b	%d3,%d4
	bra.s	bblt_store
bblt_xor:
	and.b	%d7,%d3
	eor.b	%d3,%d4
	bra.s	bblt_store
bblt_and:
	move.b	%d7,%d2
	not.b	%d2
	or.b	%d3,%d2
	and.b	%d2,%d4
bblt_store:
	move.b	%d4,(%a0)+
	| Advance to next dest byte
	move.w	%d0,%d2
	andi.w	#7,%d2
	moveq	#8,%d3
	sub.w	%d2,%d3
	add.w	%d3,%d0
	bra	bblt_byte

bblt_next_row:
	adda.l	%d6,%a2
	adda.l	%a4,%a3
	subq.w	#1,%d5
	bne	bblt_row

bblt_done:
	movem.l	(%sp)+,%d2-%d7/%a2-%a5
	rts

