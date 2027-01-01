/*
 * lwIP compiler/architecture port for the crisp OS (m68k, big-endian)
 */
#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H

#include <stdint.h>
#include <stddef.h>

#define BYTE_ORDER BIG_ENDIAN
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
#define X8_F  "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"

#define LWIP_PLATFORM_DIAG(x)   do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { } while (0)

unsigned int crisp_lwip_rand(void);
#define LWIP_RAND() (crisp_lwip_rand())

uint32_t sys_now(void);

uint16_t crisp_inet_chksum_asm(const void *dataptr, int len);
uint16_t crisp_chksum_copy_asm(void *dst, const void *src, int len);
#define LWIP_CHKSUM(dataptr, len) crisp_inet_chksum_asm((dataptr), (len))
#define LWIP_CHKSUM_COPY(dst, src, len) crisp_chksum_copy_asm((dst), (src), (len))

#define PACK_STRUCT_BEGIN
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define PACK_STRUCT_END
#define PACK_STRUCT_FIELD(x) x

#endif /* LWIP_ARCH_CC_H */
