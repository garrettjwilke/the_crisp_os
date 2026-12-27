/*
 *  Direct CRX1 relocatable executable emitter for TinyCC (the crisp OS)
 *
 *  Matches scripts/elf2crisp.py and src/kernel/proc/proc.c:
 *    - 32-byte big-endian CRX1 header
 *    - Flat image: .text.entry + .text + .rodata + .data (padded to 4B)
 *    - Sorted, deduplicated 32-bit big-endian R_68K_32 relocation offsets
 */
#include "tcc.h"

#ifdef TCC_TARGET_CRISP

static int cmp_u32(const void *a, const void *b)
{
    uint32_t ua = *(const uint32_t *)a;
    uint32_t ub = *(const uint32_t *)b;
    if (ua < ub) return -1;
    if (ua > ub) return 1;
    return 0;
}

static int is_text_entry_sec(const Section *s)
{
    return strcmp(s->name, ".text.entry") == 0;
}

static int crisp_add_crt0(TCCState *s1)
{
    char buf[1024];
    int i;
    for (i = 0; i < s1->nb_library_paths; i++) {
        snprintf(buf, sizeof(buf), "%s/crt0.o", s1->library_paths[i]);
        if (tcc_add_file_internal(s1, buf, AFF_TYPE_BIN) == 0)
            return 0;
    }
    for (i = 0; i < s1->nb_crt_paths; i++) {
        snprintf(buf, sizeof(buf), "%s/crt0.o", s1->crt_paths[i]);
        if (tcc_add_file_internal(s1, buf, AFF_TYPE_BIN) == 0)
            return 0;
    }
    return tcc_error_noabort("file 'crt0.o' not found");
}

static int crisp_add_runtime(TCCState *s1)
{
    if (!s1->nostdlib) {
        crisp_add_crt0(s1);
        if (tcc_add_library(s1, "crisp") < 0)
            tcc_error_noabort("library 'crisp' not found");
        if (tcc_add_library(s1, "gcc") < 0)
            tcc_error_noabort("library 'gcc' not found");
    }
    return s1->nb_errors ? -1 : 0;
}

/* Classify ALLOC sections into layout buckets matching src/api/app.ld:
 *   0: .text.entry
 *   1: executable PROGBITS (.text, .text.*)
 *   2: read-only PROGBITS (.rodata, .rodata.*)
 *   3: writable PROGBITS (.data, .data.*, .init_array, etc.)
 *   4: NOBITS (.bss, .bss.*, COMMON)
 *  -1: non-ALLOC (ignored in runtime image)
 */
static int crisp_sec_bucket(const Section *s)
{
    if (!s || !(s->sh_flags & SHF_ALLOC) || s->data_offset == 0)
        return -1;
    if (s->sh_type == SHT_NOBITS)
        return 4;
    if (is_text_entry_sec(s))
        return 0;
    if (s->sh_flags & SHF_EXECINSTR)
        return 1;
    if (!(s->sh_flags & SHF_WRITE))
        return 2;
    return 3;
}

static uint32_t align_up(uint32_t v, uint32_t a)
{
    if (a < 2)
        a = 2;
    return (v + a - 1) & ~(a - 1);
}

ST_FUNC int crisp_output_file(TCCState *s1, const char *filename)
{
    FILE *fp = NULL;
    uint8_t *image = NULL;
    uint32_t *relocs = NULL;
    int reloc_cap = 0, reloc_cnt = 0;
    uint32_t addr = 0;
    uint32_t load_end = 0;
    uint32_t bss_size = 0;
    addr_t entry_addr = 0;
    uint32_t flags = 0;
    uint32_t stack_size = 0;
    int i, b;
    int ret = -1;

    if (crisp_add_runtime(s1) < 0)
        return -1;

    resolve_common_syms(s1);

    /* Assign virtual addresses starting at 0x00000000 */
    for (b = 0; b <= 4; b++) {
        if (b == 4) {
            addr = (addr + 3U) & ~3U;
            load_end = addr;
        }
        for (i = 1; i < s1->nb_sections; i++) {
            Section *s = s1->sections[i];
            if (crisp_sec_bucket(s) != b)
                continue;
            uint32_t align = (uint32_t)s->sh_addralign;
            if (b >= 2 && align < 4)
                align = 4;
            addr = align_up(addr, align);
            s->sh_addr = addr;
            addr += (uint32_t)s->data_offset;
        }
    }
    addr = (addr + 3U) & ~3U;
    bss_size = addr - load_end;

    /* Resolve symbols and apply all relocations */
    relocate_syms(s1, s1->symtab, 0);
    if (s1->nb_errors)
        goto cleanup;

    entry_addr = get_sym_addr(s1,
                              s1->elf_entryname ? s1->elf_entryname : "_start",
                              1, 0);
    if (s1->nb_errors)
        goto cleanup;

    relocate_sections(s1);
    if (s1->nb_errors)
        goto cleanup;

    /* Assemble flat loadable image */
    image = tcc_mallocz(load_end ? load_end : 4);
    for (i = 1; i < s1->nb_sections; i++) {
        Section *s = s1->sections[i];
        int bucket = crisp_sec_bucket(s);
        if (bucket < 0 || bucket == 4)
            continue;
        if (s->data && s->data_offset > 0)
            memcpy(image + s->sh_addr, s->data, s->data_offset);
    }

    /* Gather all R_68K_32 relocation offsets in loadable sections */
    for (i = 1; i < s1->nb_sections; i++) {
        Section *sr = s1->sections[i];
        Section *ts;
        ElfW_Rel *rel, *rel_end;
        int bucket;

        if (sr->sh_type != SHT_RELX)
            continue;
        if (sr->sh_info <= 0 || sr->sh_info >= s1->nb_sections)
            continue;
        ts = s1->sections[sr->sh_info];
        bucket = crisp_sec_bucket(ts);
        if (bucket < 0 || bucket == 4)
            continue;

        rel_end = (ElfW_Rel *)(sr->data + sr->data_offset);
        for (rel = (ElfW_Rel *)sr->data; rel < rel_end; rel++) {
            int type = ELFW(R_TYPE)(rel->r_info);
            int sym_idx = ELFW(R_SYM)(rel->r_info);
            if (type != R_68K_32)
                continue;
            if (sym_idx > 0 && sym_idx < (int)(s1->symtab->data_offset / sizeof(ElfW(Sym)))) {
                ElfW(Sym) *sym = &((ElfW(Sym) *)s1->symtab->data)[sym_idx];
                if (sym->st_shndx == SHN_ABS)
                    continue;
            }
            uint32_t roff = (uint32_t)(ts->sh_addr + rel->r_offset);
            if (roff + 4 > load_end) {
                tcc_error_noabort("CRX1 reloc out of bounds: 0x%x (load_end=0x%x)",
                                  (unsigned)roff, (unsigned)load_end);
                goto cleanup;
            }
            if (reloc_cnt >= reloc_cap) {
                reloc_cap = reloc_cap ? reloc_cap * 2 : 256;
                relocs = tcc_realloc(relocs, (size_t)reloc_cap * sizeof(uint32_t));
            }
            relocs[reloc_cnt++] = roff;
        }
    }

    /* Sort and deduplicate relocations */
    if (reloc_cnt > 1) {
        int out_cnt = 1;
        qsort(relocs, (size_t)reloc_cnt, sizeof(uint32_t), cmp_u32);
        for (i = 1; i < reloc_cnt; i++) {
            if (relocs[i] != relocs[out_cnt - 1])
                relocs[out_cnt++] = relocs[i];
        }
        reloc_cnt = out_cnt;
    }

    /* Determine GUI flag and stack size */
    if (s1->crisp_gui >= 0) {
        flags = (uint32_t)(s1->crisp_gui ? 1 : 0);
    } else {
        /* Auto-detect GUI app if gui_libc / api_call symbols are linked */
        if (find_elf_sym(s1->symtab, "ui_win_create") != 0 ||
            find_elf_sym(s1->symtab, "gfx_get_info") != 0)
            flags = 1;
        else
            flags = 0;
    }

    if (s1->crisp_stack > 0)
        stack_size = s1->crisp_stack;
    else
        stack_size = flags ? 32768U : 16384U;

    /* Write CRX1 output file */
    fp = fopen(filename, "wb");
    if (!fp) {
        tcc_error_noabort("could not write '%s': %s", filename, strerror(errno));
        goto cleanup;
    }

    {
        uint8_t hdr[32];
        hdr[0] = 'C'; hdr[1] = 'R'; hdr[2] = 'X'; hdr[3] = '1';
        write32be(hdr + 4,  load_end);
        write32be(hdr + 8,  0);
        write32be(hdr + 12, bss_size);
        write32be(hdr + 16, (uint32_t)entry_addr);
        write32be(hdr + 20, (uint32_t)reloc_cnt);
        write32be(hdr + 24, stack_size);
        write32be(hdr + 28, flags);
        if (fwrite(hdr, 1, 32, fp) != 32) {
            tcc_error_noabort("write error on '%s'", filename);
            goto cleanup;
        }
    }

    if (load_end > 0 && fwrite(image, 1, load_end, fp) != load_end) {
        tcc_error_noabort("write error on '%s'", filename);
        goto cleanup;
    }

    for (i = 0; i < reloc_cnt; i++) {
        uint8_t buf[4];
        write32be(buf, relocs[i]);
        if (fwrite(buf, 1, 4, fp) != 4) {
            tcc_error_noabort("write error on '%s'", filename);
            goto cleanup;
        }
    }

    if (s1->verbose) {
        printf("crisp_crx1: %s: code+data=%u bss=%u relocs=%d stack=%u flags=%u\n",
               filename, (unsigned)load_end, (unsigned)bss_size,
               reloc_cnt, (unsigned)stack_size, (unsigned)flags);
    }

    ret = 0;

cleanup:
    if (fp) fclose(fp);
    tcc_free(image);
    tcc_free(relocs);
    return ret;
}

#endif /* TCC_TARGET_CRISP */
