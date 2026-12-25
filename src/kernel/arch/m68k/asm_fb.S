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
	bne.s	invr_mid_loop
	| x1 aligned: include last byte in the full-byte run
	addq.l	#1,%a0
invr_mid_loop:
	cmpa.l	%a0,%a1
	bcc.s	invr_tail
	eori.b	#0xFF,(%a1)+
	bra.s	invr_mid_loop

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
	bne.s	fillr_mid_go
	addq.l	#1,%a0
fillr_mid_go:
	move.l	%a3,%d1
fillr_mid_loop:
	cmpa.l	%a0,%a1
	bcc.s	fillr_tail
	move.b	%d1,(%a1)+
	bra.s	fillr_mid_loop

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
|                          uint32_t invert)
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
	move.l	52(%sp),%d3		| invert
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
	bne.s	blit16_inv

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

blit16_inv:
	| Replace the glyph box: black where the source bit is clear
	move.l	%d0,%d1
	not.l	%d1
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

| void fb_cursor_save_asm(uint8_t *save, const uint8_t *src, uint32_t stride)
| Copies 16 rows of 3 bytes. Caller guarantees the 3 bytes exist.
	.globl	fb_cursor_save_asm
fb_cursor_save_asm:
	movea.l	4(%sp),%a0
	movea.l	8(%sp),%a1
	move.l	12(%sp),%d0
	moveq	#15,%d1
fcs_loop:
	move.b	(%a1),(%a0)+
	move.b	1(%a1),(%a0)+
	move.b	2(%a1),(%a0)+
	adda.l	%d0,%a1
	dbra	%d1,fcs_loop
	rts

| void fb_cursor_restore_asm(uint8_t *dst, const uint8_t *save, uint32_t stride)
	.globl	fb_cursor_restore_asm
fb_cursor_restore_asm:
	movea.l	4(%sp),%a0
	movea.l	8(%sp),%a1
	move.l	12(%sp),%d0
	moveq	#15,%d1
fcr_loop:
	move.b	(%a1)+,(%a0)
	move.b	(%a1)+,1(%a0)
	move.b	(%a1)+,2(%a0)
	adda.l	%d0,%a0
	dbra	%d1,fcr_loop
	rts

| void fb_cursor_blit_asm(uint8_t *dst, uint32_t stride, uint32_t shift,
|                         const uint16_t *mask, const uint16_t *ink,
|                         const uint8_t *save)
| dst is the first of 3 bytes on the cursor's top row.
	.globl	fb_cursor_blit_asm
fb_cursor_blit_asm:
	movem.l	%d2-%d7/%a2-%a3,-(%sp)
	movea.l	36(%sp),%a0
	move.l	40(%sp),%d7
	move.l	44(%sp),%d6		| shift
	movea.l	48(%sp),%a1
	movea.l	52(%sp),%a2
	movea.l	56(%sp),%a3
	moveq	#15,%d5
fcb_row:
	moveq	#0,%d0
	move.w	(%a1)+,%d0
	lsl.l	#8,%d0
	lsr.l	%d6,%d0			| mask in bits 23..0
	moveq	#0,%d1
	move.w	(%a2)+,%d1
	lsl.l	#8,%d1
	lsr.l	%d6,%d1			| ink in bits 23..0

	| byte 0
	move.l	%d0,%d2
	lsr.l	#8,%d2
	lsr.l	#8,%d2
	move.l	%d1,%d3
	lsr.l	#8,%d3
	lsr.l	#8,%d3
	move.b	(%a3)+,%d4
	not.b	%d2
	and.b	%d2,%d4
	or.b	%d3,%d4
	move.b	%d4,(%a0)

	| byte 1
	move.l	%d0,%d2
	lsr.l	#8,%d2
	move.l	%d1,%d3
	lsr.l	#8,%d3
	move.b	(%a3)+,%d4
	not.b	%d2
	and.b	%d2,%d4
	or.b	%d3,%d4
	move.b	%d4,1(%a0)

	| byte 2
	move.b	(%a3)+,%d4
	move.b	%d0,%d2
	not.b	%d2
	and.b	%d2,%d4
	or.b	%d1,%d4
	move.b	%d4,2(%a0)

	adda.l	%d7,%a0
	dbra	%d5,fcb_row
	movem.l	(%sp)+,%d2-%d7/%a2-%a3
	rts

