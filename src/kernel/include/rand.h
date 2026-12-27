/* the crisp kernel — ChaCha20 CSPRNG (/dev/urandom & SYS_GETRANDOM) */
#ifndef THE_CRISP_RAND_H
#define THE_CRISP_RAND_H

#include <stdint.h>
#include <stddef.h>

void krand_mix(uint32_t v);
void krand_bytes(void *out, size_t len);

#endif
