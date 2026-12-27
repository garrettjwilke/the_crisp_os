/* the crisp OS — <setjmp.h> */
#ifndef _CRISP_SETJMP_H
#define _CRISP_SETJMP_H

#include <stdint.h>

/* Saved state: return PC + d2-d7 + a2-a7 (13 x 32-bit words) */
typedef uint32_t jmp_buf[13];

int  setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);

#endif
