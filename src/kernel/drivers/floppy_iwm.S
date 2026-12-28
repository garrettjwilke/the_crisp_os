| the crisp kernel — IWM GCR byte capture
|
| A Sony 800K drive delivers one GCR byte about every 16 us. This loop
| polls the IWM data register and stores each ready byte. Callers must
| mask interrupts and put the IWM in data mode first.
|
| int floppy_iwm_capture(uint8_t *dst, int nbytes)
| Returns 0, or -1 if a byte did not arrive in time.

	.text
	.globl	floppy_iwm_capture

	.equ	Q6L, 0xDFF9FF
	.equ	IDLE_POLLS, 200
	| A formatted 800K track delivers bytes steadily. Cap total polls so a
	| blank or noisy disk cannot keep interrupts masked for seconds.
	.equ	POLL_BUDGET, 300000

floppy_iwm_capture:
	| d2/d3 are callee-saved. Callers keep the saved SR in d2 across this
	| routine; clobbering it made irq_restore() write a poll counter into SR
	| and drop the machine into user mode.
	movem.l	%d2-%d3,-(%sp)
	move.l	12(%sp),%a0		| dst
	move.l	16(%sp),%d1		| nbytes
	ble	.Lfail
	subq.l	#1,%d1
	lea	Q6L,%a1
	move.l	#POLL_BUDGET,%d3
.Lnext:
	move.w	#IDLE_POLLS,%d2
.Lpoll:
	subq.l	#1,%d3
	beq	.Lfail
	move.b	(%a1),%d0
	bmi.s	.Lgot
	dbra	%d2,.Lpoll
	bra	.Lfail
.Lgot:
	move.b	%d0,(%a0)+
	dbra	%d1,.Lnext
	| dbra counts a 16-bit value; nbytes fits because callers stay under 32K.
	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d3
	rts
.Lfail:
	moveq	#-1,%d0
	movem.l	(%sp)+,%d2-%d3
	rts

	| int floppy_iwm_write(const uint8_t *src, int nbytes)
	| Writes GCR bytes with the Sony handshake. A 68000 C loop is too
	| slow for the ~16 us byte window and underruns the IWM.
	| Returns 0, or -1 if the controller never became ready.

	.equ	Q6H, 0xDFFBFF
	.equ	Q7L, 0xDFFDFF
	.equ	Q7H, 0xDFFFFF
	.equ	WRITE_POLLS, 20000

	.globl	floppy_iwm_write
floppy_iwm_write:
	movem.l	%d2-%d3/%a2,-(%sp)
	move.l	16(%sp),%a0		| src
	move.l	20(%sp),%d1		| nbytes
	ble	.Lwfail
	lea	Q6L,%a1
	lea	Q6H,%a2
	| Enter write mode, then load the first byte.
	tst.b	(%a2)
	move.b	(%a0)+,%d0
	ori.b	#0x80,%d0
	move.b	%d0,Q7H
	subq.l	#1,%d1
	beq	.Lwdrain
.Lwnext:
	move.l	#WRITE_POLLS,%d3
.Lwwait:
	move.b	(%a1),%d2		| handshake: Q6 off, Q7 on
	bmi.s	.Lwready
	subq.l	#1,%d3
	bne	.Lwwait
	bra	.Lwfail
.Lwready:
	move.b	(%a0)+,%d0
	ori.b	#0x80,%d0
	move.b	%d0,(%a2)		| data register: Q6 on, Q7 on
	subq.l	#1,%d1
	bne	.Lwnext
.Lwdrain:
	| Let the last byte leave the shifter before dropping write mode.
	move.l	#WRITE_POLLS,%d3
.Lwdwait:
	move.b	(%a1),%d2
	bmi.s	.Lwdone
	subq.l	#1,%d3
	bne	.Lwdwait
.Lwdone:
	move.b	Q7L,%d0
	move.b	Q6L,%d0
	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d3/%a2
	rts
.Lwfail:
	move.b	Q7L,%d0
	move.b	Q6L,%d0
	moveq	#-1,%d0
	movem.l	(%sp)+,%d2-%d3/%a2
	rts
