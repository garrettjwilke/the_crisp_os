/*
 *  MC68000 ELF relocation support for TinyCC (the crisp OS)
 */
#ifdef TARGET_DEFS_ONLY

#define EM_TCC_TARGET EM_68K

#define R_DATA_32   R_68K_32
#define R_DATA_PTR  R_68K_32
#define R_JMP_SLOT  R_68K_JMP_SLOT
#define R_GLOB_DAT  R_68K_GLOB_DAT
#define R_COPY      R_68K_COPY
#define R_RELATIVE  R_68K_RELATIVE

#define R_NUM       R_68K_NUM

#define ELF_START_ADDR 0x00000000
#define ELF_PAGE_SIZE  0x1000

#define PCRELATIVE_DLLPLT 0
#define RELOCATE_DLLPLT 0

#else /* !TARGET_DEFS_ONLY */

#include "tcc.h"

#ifdef NEED_RELOC_TYPE
ST_FUNC int code_reloc(int reloc_type)
{
    switch (reloc_type) {
    case R_68K_NONE:
    case R_68K_32:
    case R_68K_16:
    case R_68K_8:
    case R_68K_COPY:
    case R_68K_GLOB_DAT:
    case R_68K_RELATIVE:
        return 0;

    case R_68K_PC32:
    case R_68K_PC16:
    case R_68K_PC8:
    case R_68K_PLT32:
    case R_68K_PLT16:
    case R_68K_PLT8:
    case R_68K_JMP_SLOT:
        return 1;
    }
    return -1;
}

ST_FUNC int gotplt_entry_type(int reloc_type)
{
    switch (reloc_type) {
    case R_68K_NONE:
    case R_68K_32:
    case R_68K_16:
    case R_68K_8:
    case R_68K_PC32:
    case R_68K_PC16:
    case R_68K_PC8:
    case R_68K_COPY:
    case R_68K_GLOB_DAT:
    case R_68K_JMP_SLOT:
    case R_68K_RELATIVE:
        return NO_GOTPLT_ENTRY;
    }
    return -1;
}

#ifdef NEED_BUILD_GOT
ST_FUNC unsigned create_plt_entry(TCCState *s1, unsigned got_offset, struct sym_attr *attr)
{
    (void)s1; (void)got_offset; (void)attr;
    return 0;
}
ST_FUNC void relocate_plt(TCCState *s1)
{
    (void)s1;
}
#endif
#endif /* NEED_RELOC_TYPE */

ST_FUNC void relocate(TCCState *s1, ElfW_Rel *rel, int type, unsigned char *ptr,
                      addr_t addr, addr_t val)
{
    int sym_index = ELFW(R_SYM)(rel->r_info);
    (void)sym_index;

    switch (type) {
    case R_68K_NONE:
        return;

    case R_68K_32:
        /* S + A (TCC already added rel->r_addend to val for SHT_RELA) */
        write32be(ptr, (uint32_t)val);
        return;

    case R_68K_16:
        write16be(ptr, (uint16_t)val);
        return;

    case R_68K_8:
        *ptr = (unsigned char)val;
        return;

    case R_68K_PC32:
        write32be(ptr, (uint32_t)(val - addr));
        return;

    case R_68K_PC16: {
        int32_t diff = (int32_t)(val - addr);
        if (diff < -32768 || diff > 32767)
            tcc_error_noabort("R_68K_PC16 overflow: %d", (int)diff);
        write16be(ptr, (uint16_t)diff);
        return;
    }

    case R_68K_PC8: {
        int32_t diff = (int32_t)(val - addr);
        if (diff < -128 || diff > 127)
            tcc_error_noabort("R_68K_PC8 overflow: %d", (int)diff);
        *ptr = (unsigned char)diff;
        return;
    }

    default:
        tcc_error_noabort("unsupported m68k relocation type %d at 0x%x",
                          type, (unsigned)addr);
        return;
    }
}

#endif /* !TARGET_DEFS_ONLY */
