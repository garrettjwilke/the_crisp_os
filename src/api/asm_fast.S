| the crisp API — 68000 helpers for CRC-32, byte scanning, and DEFLATE
|
| uint32_t crisp_crc32_ieee(const uint32_t *tab, const unsigned char *data, size_t len)
| size_t   crisp_scan_until(const unsigned char *p, size_t n, unsigned char c)
| size_t   crisp_scan_text_run(const unsigned char *p, size_t n)
| int      crisp_inflate_codes(struct crisp_inf_fast *s)

	.text
	.globl	crisp_crc32_ieee
crisp_crc32_ieee:
	movem.l	%d2-%d4,-(%sp)
	movea.l	16(%sp),%a0		| tab
	movea.l	20(%sp),%a1		| data
	move.l	24(%sp),%d1		| len
	move.l	#0xFFFFFFFF,%d0		| crc
	tst.l	%d1
	beq.s	crc_done
	moveq	#0,%d3
	move.l	%d1,%d4
	swap	%d4			| high 16 bits of count
	subq.w	#1,%d1
	bcs.s	crc_hi_dec
#ifdef __mc68020__
	.balignw	4, 0x4E71
crc_loop:
	move.b	(%a1)+,%d3
	eor.b	%d0,%d3
	lsr.l	#8,%d0
	move.l	(%a0,%d3.w*4),%d2
	eor.l	%d2,%d0
	moveq	#0,%d3
	dbra	%d1,crc_loop
#else
crc_loop:
	move.b	(%a1)+,%d3
	eor.b	%d0,%d3
	add.w	%d3,%d3
	add.w	%d3,%d3
	lsr.l	#8,%d0
	move.l	(%a0,%d3.w),%d2
	eor.l	%d2,%d0
	moveq	#0,%d3
	dbra	%d1,crc_loop
#endif
crc_hi_dec:
	subq.w	#1,%d4
	bcc.s	crc_loop
crc_done:
	eor.l	#0xFFFFFFFF,%d0
	movem.l	(%sp)+,%d2-%d4
	rts

	.globl	crisp_scan_until
crisp_scan_until:
	move.l	%d2,-(%sp)
	movea.l	8(%sp),%a0		| p
	move.l	12(%sp),%d1		| n
	move.l	16(%sp),%d0		| c
	movea.l	%a0,%a1
	tst.l	%d1
	beq.s	scan_done
	move.l	%d1,%d2
	swap	%d2
	subq.w	#1,%d1
	bcs.s	scan_hi_dec
scan_loop:
	cmp.b	(%a0)+,%d0
	dbeq	%d1,scan_loop
	beq.s	scan_hit
scan_hi_dec:
	subq.w	#1,%d2
	bcc.s	scan_loop
scan_done:
	move.l	%a0,%d0
	sub.l	%a1,%d0
	move.l	(%sp)+,%d2
	rts
scan_hit:
	subq.l	#1,%a0
	move.l	%a0,%d0
	sub.l	%a1,%d0
	move.l	(%sp)+,%d2
	rts

| Scan forward while *p > 32 (non-whitespace/non-control text run).
| size_t crisp_scan_text_run(const unsigned char *p, size_t n)
	.globl	crisp_scan_text_run
crisp_scan_text_run:
	move.l	%d2,-(%sp)
	movea.l	8(%sp),%a0		| p
	move.l	12(%sp),%d1		| n
	movea.l	%a0,%a1
	tst.l	%d1
	beq.s	trun_done
	moveq	#32,%d0
	move.l	%d1,%d2
	swap	%d2
	subq.w	#1,%d1
	bcs.s	trun_hi_dec
trun_loop:
	cmp.b	(%a0)+,%d0
	dbcc	%d1,trun_loop		| stop when 32 >= byte (i.e. byte <= 32)
	bcc.s	trun_hit
trun_hi_dec:
	subq.w	#1,%d2
	bcc.s	trun_loop
trun_done:
	move.l	%a0,%d0
	sub.l	%a1,%d0
	move.l	(%sp)+,%d2
	rts
trun_hit:
	subq.l	#1,%a0
	move.l	%a0,%d0
	sub.l	%a1,%d0
	move.l	(%sp)+,%d2
	rts

| In-memory DEFLATE codes() loop.
| int crisp_inflate_codes(struct crisp_inf_fast *s)
| Layout must match ports/nugbook/src/inflate.c:
|   0 in, 4 in_len, 8 in_pos, 12 out, 16 out_cap, 20 out_pos,
|   24 bitbuf, 28 bitcnt, 32 ltab, 36 dtab, 40 lcount, 44 lsym,
|   48 dcount, 52 dsym
|
| Live registers:
|   a2 s, a3 in, a4 out cursor, a6 out end
|   d4 in_len, d5 in_pos, d6 bitcnt, d7 bitbuf

	.globl	crisp_inflate_codes
crisp_inflate_codes:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	movea.l	48(%sp),%a2
	movea.l	(%a2),%a3
	move.l	4(%a2),%d4
	move.l	8(%a2),%d5
	movea.l	12(%a2),%a4
	adda.l	20(%a2),%a4
	movea.l	12(%a2),%a6
	adda.l	16(%a2),%a6
	move.l	24(%a2),%d7
	move.l	28(%a2),%d6

inf_loop:
	movea.l	32(%a2),%a5
	movea.l	40(%a2),%a0
	movea.l	44(%a2),%a1
	bsr	inf_decode
	tst.l	%d0
	bmi	inf_fail1
	cmpi.l	#256,%d0
	beq	inf_ok
	bcs	inf_literal

	| Length/distance pair. d0 is 257..285
	subi.l	#257,%d0
	cmpi.l	#29,%d0
	bcc	inf_fail3
	move.l	%d0,%d2			| length symbol
	lea	inf_lext(%pc),%a0
	add.w	%d0,%d0
	move.w	(%a0,%d0.w),%d1
	bsr	inf_need
	tst.l	%d0
	bmi	inf_fail4
	lea	inf_lens(%pc),%a0
	move.w	%d2,%d1
	add.w	%d1,%d1
	moveq	#0,%d3
	move.w	(%a0,%d1.w),%d3
	add.l	%d0,%d3			| match length

	movea.l	36(%a2),%a5
	movea.l	48(%a2),%a0
	movea.l	52(%a2),%a1
	bsr	inf_decode
	tst.l	%d0
	bmi	inf_fail5
	cmpi.l	#30,%d0
	bcc	inf_fail5
	move.l	%d0,%d2			| dist symbol
	lea	inf_dext(%pc),%a0
	add.w	%d0,%d0
	move.w	(%a0,%d0.w),%d1
	bsr	inf_need
	tst.l	%d0
	bmi	inf_fail6
	lea	inf_dists(%pc),%a0
	move.w	%d2,%d1
	add.w	%d1,%d1
	move.w	(%a0,%d1.w),%d1
	andi.l	#0xFFFF,%d1
	add.l	%d0,%d1			| distance

	| Copy match of d3 bytes from distance d1.
	move.l	%a4,%d0
	sub.l	12(%a2),%d0		| out_pos
	cmp.l	%d0,%d1
	bhi	inf_fail8
	move.l	%a6,%d0
	sub.l	%a4,%d0			| remaining
	cmp.l	%d0,%d3
	bhi	inf_fail8
	movea.l	%a4,%a0
	suba.l	%d1,%a0			| src
	| DEFLATE match length d3 is always 3..258; inline dbra avoids
	| expensive stack/jsr memcpy overhead on short matches!
	cmpi.l	#32,%d3
	bls.s	inf_copy_inline
	cmp.l	%d3,%d1
	bcc.s	inf_copy_fwd
	cmpi.l	#1,%d1
	bne.s	inf_copy_inline
	moveq	#0,%d0
	move.b	-1(%a4),%d0
	move.l	%d3,-(%sp)
	move.l	%d0,-(%sp)
	move.l	%a4,-(%sp)
	jsr	memset
	lea	12(%sp),%sp
	adda.l	%d3,%a4
	bra	inf_loop
inf_copy_inline:
	subq.w	#1,%d3
inf_copy_il_loop:
	move.b	(%a0)+,(%a4)+
	dbra	%d3,inf_copy_il_loop
	bra	inf_loop
inf_copy_fwd:
	move.l	%d3,-(%sp)
	move.l	%a0,-(%sp)
	move.l	%a4,-(%sp)
	jsr	memcpy
	lea	12(%sp),%sp
	adda.l	%d3,%a4
	bra	inf_loop

inf_literal:
	cmpa.l	%a6,%a4
	bcc	inf_fail2
	move.b	%d0,(%a4)+
	bra	inf_loop

inf_ok:
	moveq	#0,%d0
	bra	inf_store
inf_fail1:
	moveq	#-1,%d0
	bra	inf_store
inf_fail2:
	moveq	#-2,%d0
	bra	inf_store
inf_fail3:
	moveq	#-3,%d0
	bra	inf_store
inf_fail4:
	moveq	#-4,%d0
	bra	inf_store
inf_fail5:
	moveq	#-5,%d0
	bra	inf_store
inf_fail6:
	moveq	#-6,%d0
	bra	inf_store
inf_fail8:
	moveq	#-8,%d0

inf_store:
	move.l	%d5,8(%a2)
	move.l	%a4,%d1
	sub.l	12(%a2),%d1
	move.l	%d1,20(%a2)
	move.l	%d7,24(%a2)
	move.l	%d6,28(%a2)
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| Fill up to 32 bits from the input buffer.
inf_fill:
	cmpi.l	#24,%d6
	bgt.s	inf_fill_done
	cmp.l	%d4,%d5
	bcc.s	inf_fill_done
	moveq	#0,%d0
	move.b	(%a3,%d5.l),%d0
	lsl.l	%d6,%d0
	or.l	%d0,%d7
	addq.l	#8,%d6
	addq.l	#1,%d5
	bra.s	inf_fill
inf_fill_done:
	rts

| Consume d1 bits. Value in d0, or -1. Preserves d2-d7/a2-a6.
inf_need:
	move.l	%d2,-(%sp)
	tst.w	%d1
	bne.s	inf_need_go
	moveq	#0,%d0
	move.l	(%sp)+,%d2
	rts
inf_need_go:
	bsr	inf_fill
	cmp.l	%d1,%d6
	bcs	inf_need_fail
	move.l	%d7,%d0
	move.l	%d1,%d2
	moveq	#1,%d1
	lsl.l	%d2,%d1
	subq.l	#1,%d1
	and.l	%d1,%d0
	lsr.l	%d2,%d7
	sub.l	%d2,%d6
	move.l	(%sp)+,%d2
	rts
inf_need_fail:
	moveq	#-1,%d0
	move.l	(%sp)+,%d2
	rts

| Decode one Huffman symbol. a5=look, a0=count, a1=symbols. Result in d0.
inf_decode:
	bsr	inf_fill
	cmpi.l	#12,%d6
	bcs	inf_slow
	move.l	%d7,%d0
	andi.l	#4095,%d0
	add.l	%d0,%d0
	moveq	#0,%d1
	move.w	(%a5,%d0.l),%d1
	beq	inf_slow
	move.w	%d1,%d0
	lsr.w	#8,%d0
	lsr.w	#1,%d0			| length = packed >> 9
	cmp.l	%d0,%d6
	bcs	inf_slow
	andi.l	#511,%d1
	lsr.l	%d0,%d7
	sub.l	%d0,%d6
	move.l	%d1,%d0
	rts

inf_slow:
	| Canonical decode. Stack: len, index. d2=code, d3=first.
	movem.l	%d2-%d3,-(%sp)
	clr.l	-(%sp)			| index
	move.l	#1,-(%sp)		| len
	moveq	#0,%d2			| code
	moveq	#0,%d3			| first
inf_slow_loop:
	move.l	(%sp),%d0
	cmpi.l	#15,%d0
	bhi	inf_slow_fail
	moveq	#1,%d1
	bsr	inf_need
	tst.l	%d0
	bmi	inf_slow_fail
	or.l	%d0,%d2
	move.l	(%sp),%d0
	add.l	%d0,%d0
	moveq	#0,%d1
	move.w	(%a0,%d0.w),%d1		| count[len]
	cmp.l	%d1,%d2
	bcs	inf_slow_hit		| code < count => code-count < first
	move.l	%d2,%d0
	sub.l	%d1,%d0			| code - count
	cmp.l	%d3,%d0
	bcs	inf_slow_hit
	add.l	%d1,4(%sp)		| index += count
	add.l	%d1,%d3
	lsl.l	#1,%d3
	lsl.l	#1,%d2
	addq.l	#1,(%sp)
	bra	inf_slow_loop
inf_slow_hit:
	move.l	%d2,%d0
	sub.l	%d3,%d0
	add.l	4(%sp),%d0		| index + (code - first)
	add.l	%d0,%d0
	moveq	#0,%d1
	move.w	(%a1,%d0.w),%d1
	move.l	%d1,%d0
	addq.l	#8,%sp
	movem.l	(%sp)+,%d2-%d3
	rts
inf_slow_fail:
	addq.l	#8,%sp
	movem.l	(%sp)+,%d2-%d3
	moveq	#-1,%d0
	rts

	.align	2
inf_lens:
	.short	3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31
	.short	35,43,51,59,67,83,99,115,131,163,195,227,258
inf_lext:
	.short	0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2
	.short	3,3,3,3,4,4,4,4,5,5,5,5,0
inf_dists:
	.short	1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193
	.short	257,385,513,769,1025,1537,2049,3073,4097,6145
	.short	8193,12289,16385,24577
inf_dext:
	.short	0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6
	.short	7,7,8,8,9,9,10,10,11,11,12,12,13,13

| int crisp_find_fmt_run(const uint8_t *fmt, int len, uint8_t val)
| Scan up to len bytes of fmt[] and return the length of the prefix whose bytes
| all equal val (used by crisp-browser draw_rich_line to coalesce plain runs).
	.globl	crisp_find_fmt_run
crisp_find_fmt_run:
	movea.l	4(%sp),%a0		| fmt
	move.l	8(%sp),%d0		| len
	move.l	12(%sp),%d1		| val (low byte)
	tst.l	%d0
	ble.s	ffr_zero
	movea.l	%a0,%a1			| start
	subq.l	#1,%d0			| dbra count (len <= 65535)
ffr_loop:
	cmp.b	(%a0)+,%d1
	dbne	%d0,ffr_loop
	beq.s	ffr_all
	subq.l	#1,%a0			| mismatch byte
ffr_all:
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts
ffr_zero:
	moveq	#0,%d0
	rts

| int crisp_scan_html_text(const char *s, int *has_amp)
| Scan NUL-terminated HTML text until '\0' or '<'.
| Sets *has_amp = 1 if '&' was seen, else 0. Returns byte length.
	.globl	crisp_scan_html_text
crisp_scan_html_text:
	movea.l	4(%sp),%a0		| s
	movea.l	8(%sp),%a1		| has_amp
	move.l	%a0,-(%sp)		| save start
	moveq	#0,%d1			| amp_flag = 0
sht_loop:
	move.b	(%a0)+,%d0
	beq.s	sht_end
	cmpi.b	#60,%d0			| '<'
	beq.s	sht_end
	cmpi.b	#38,%d0			| '&'
	bne.s	sht_loop
	moveq	#1,%d1
	bra.s	sht_loop
sht_end:
	subq.l	#1,%a0
	cmpa.w	#0,%a1
	beq.s	sht_noamp
	move.l	%d1,(%a1)
sht_noamp:
	move.l	%a0,%d0
	sub.l	(%sp)+,%d0
	rts

| size_t crisp_scan_wiki_plain(const char *p, size_t n)
| Scan up to n bytes of a nugwiki STORE payload until '\x01' or '[['.
	.globl	crisp_scan_wiki_plain
crisp_scan_wiki_plain:
	movem.l	%d2-%d3,-(%sp)
	movea.l	12(%sp),%a0		| p
	move.l	16(%sp),%d1		| n
	movea.l	%a0,%a1			| start
	tst.l	%d1
	beq.s	swp_done
	move.l	%d1,%d2
	swap	%d2			| high 16 bits
	subq.w	#1,%d1
	bcs.s	swp_hi_dec
	moveq	#1,%d3			| '\x01'
swp_loop:
	move.b	(%a0)+,%d0
	cmp.b	%d3,%d0
	beq.s	swp_hit
	cmpi.b	#91,%d0			| '['
	beq.s	swp_lbr
swp_next:
	dbra	%d1,swp_loop
swp_hi_dec:
	subq.w	#1,%d2
	bcc.s	swp_loop
swp_done:
	move.l	%a0,%d0
	sub.l	%a1,%d0
	movem.l	(%sp)+,%d2-%d3
	rts
swp_lbr:
	tst.w	%d1
	bne.s	swp_lbr_chk
	tst.w	%d2
	beq.s	swp_done		| '[' was the last byte -> plain
swp_lbr_chk:
	cmpi.b	#91,(%a0)		| next byte == '[' ?
	bne.s	swp_next
swp_hit:
	subq.l	#1,%a0
	move.l	%a0,%d0
	sub.l	%a1,%d0
	movem.l	(%sp)+,%d2-%d3
	rts

| int crisp_wiki_title_cmp(const char *a, int alen, const char *b, int blen)
| Case-insensitive MediaWiki title compare ('_' == ' ', 'A'-'Z' -> 'a'-'z').
	.globl	crisp_wiki_title_cmp
crisp_wiki_title_cmp:
	movem.l	%d2-%d4,-(%sp)
	movea.l	16(%sp),%a0		| a
	move.l	20(%sp),%d2		| alen
	movea.l	24(%sp),%a1		| b
	move.l	28(%sp),%d3		| blen
	move.l	%d2,%d4
	cmp.l	%d3,%d4
	ble.s	wtc_min_ok
	move.l	%d3,%d4			| d4 = min(alen, blen)
wtc_min_ok:
	tst.l	%d4
	ble.s	wtc_len_diff
	subq.w	#1,%d4			| title len <= 65535
	moveq	#0,%d0
	moveq	#0,%d1
wtc_loop:
	move.b	(%a0)+,%d0
	move.b	(%a1)+,%d1
	cmp.b	%d1,%d0
	beq.s	wtc_next		| fast path: exact byte match
	cmpi.b	#95,%d0			| '_'
	bne.s	wtc_a_uc
	moveq	#32,%d0			| ' '
	bra.s	wtc_b
wtc_a_uc:
	cmpi.b	#65,%d0			| 'A'
	bcs.s	wtc_b
	cmpi.b	#90,%d0			| 'Z'
	bhi.s	wtc_b
	addi.b	#32,%d0
wtc_b:
	cmpi.b	#95,%d1			| '_'
	bne.s	wtc_b_uc
	moveq	#32,%d1			| ' '
	bra.s	wtc_cmp
wtc_b_uc:
	cmpi.b	#65,%d1			| 'A'
	bcs.s	wtc_cmp
	cmpi.b	#90,%d1			| 'Z'
	bhi.s	wtc_cmp
	addi.b	#32,%d1
wtc_cmp:
	cmp.b	%d1,%d0
	bne.s	wtc_diff
wtc_next:
	dbra	%d4,wtc_loop
wtc_len_diff:
	move.l	%d2,%d0
	sub.l	%d3,%d0
	movem.l	(%sp)+,%d2-%d4
	rts
wtc_diff:
	sub.l	%d1,%d0
	movem.l	(%sp)+,%d2-%d4
	rts

| int crisp_u32_to_dec_asm(uint32_t u, char *buf_rev)
| Writes reversed ASCII decimal digits into buf_rev, returns digit count.
	.globl	crisp_u32_to_dec_asm
crisp_u32_to_dec_asm:
	move.l	4(%sp),%d0		| u
	movea.l	8(%sp),%a0		| buf_rev
	movea.l	%a0,%a1
	tst.l	%d0
	bne.s	au2d_nz
	move.b	#'0',(%a0)+
	moveq	#1,%d0
	rts
au2d_nz:
#ifdef __mc68020__
au2d_020:
	divul.l	#10,%d1:%d0		| d0 = q, d1 = rem
	addi.b	#'0',%d1
	move.b	%d1,(%a0)+
	tst.l	%d0
	bne.s	au2d_020
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts
#else
	cmpi.l	#655360,%d0
	bcs.s	au2d_small
	move.l	%d2,-(%sp)
au2d_big:
	move.l	%d0,%d1
	clr.w	%d1
	swap	%d1
	divu.w	#10,%d1
	move.w	%d1,%d2
	move.w	%d0,%d1
	divu.w	#10,%d1
	swap	%d2
	move.w	%d1,%d2
	move.l	%d2,%d0
	swap	%d1
	addi.b	#'0',%d1
	move.b	%d1,(%a0)+
	cmpi.l	#655360,%d0
	bcc.s	au2d_big
	move.l	(%sp)+,%d2
	tst.l	%d0
	beq.s	au2d_done
au2d_small:
	divu.w	#10,%d0
	swap	%d0
	addi.b	#'0',%d0
	move.b	%d0,(%a0)+
	clr.w	%d0
	swap	%d0
	bne.s	au2d_small
au2d_done:
	move.l	%a0,%d0
	sub.l	%a1,%d0
	rts
#endif
