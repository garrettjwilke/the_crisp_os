/*
 * the crisp kernel — compact freestanding RFC 1951 raw DEFLATE decompressor
 */
#ifndef THE_CRISP_INFLATE_H
#define THE_CRISP_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/*
 * Decompress raw RFC 1951 DEFLATE data (zlib wbits=-15) from src into dst.
 * Zero dynamic allocation and zero static BSS; strictly bounds-checked.
 * Returns 0 on success (writing actual length to *out_len), negative on error.
 */
int k_inflate(const uint8_t *src, size_t src_len,
              uint8_t *dst, size_t dst_cap, size_t *out_len);

#endif /* THE_CRISP_INFLATE_H */
