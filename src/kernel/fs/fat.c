/*
 * the crisp kernel — FAT16 / FAT32 filesystem driver (for /mnt host sharing)
 *
 * Handles both MBR-partitioned SCSI disks and superfloppy FAT volumes.
 * Supports stat, readdir, read, write, create, unlink, and statfs.
 */
#include "crisp.h"
#include "vfs.h"
#include "kstring.h"

typedef struct {
    blk_dev_t *dev;
    uint32_t   part_lba;
    bool       is_fat32;
    uint16_t   bytes_per_sec;
    uint8_t    sec_per_clus;
    uint16_t   rsvd_secs;
    uint8_t    num_fats;
    uint16_t   root_ents;
    uint32_t   total_secs;
    uint32_t   fat_secs;
    uint32_t   fat_lba;
    uint32_t   root_lba;      /* FAT16 fixed root dir start */
    uint32_t   root_secs;     /* FAT16 fixed root dir sector count */
    uint32_t   root_clus;     /* FAT32 root dir cluster */
    uint32_t   data_lba;
    uint32_t   total_clus;
} fat_state_t;

/* Synthetic inode encoding: we keep a small cache of resolved FAT entries */
#define FAT_ICACHE_SIZE 32
typedef struct {
    bool     used;
    uint32_t first_clus;
    uint32_t size;
    uint16_t mode;
} fat_icache_t;

static fat_state_t  g_fat;
static fat_icache_t g_icache[FAT_ICACHE_SIZE];
static uint8_t      g_fat_sec[512];
static uint8_t      g_dir_sec[512];

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static char to_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool str_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (to_lower(*a++) != to_lower(*b++))
            return false;
    }
    return *a == '\0' && *b == '\0';
}

static uint32_t clus_to_lba(const fat_state_t *f, uint32_t clus)
{
    return f->data_lba + (clus - 2U) * f->sec_per_clus;
}

static uint32_t fat_next_clus(const fat_state_t *f, uint32_t clus)
{
    if (f->is_fat32) {
        uint32_t off = clus * 4U;
        uint32_t sec = f->fat_lba + (off >> 9);
        uint32_t boff = off & 511U;
        if (blk_read(f->dev, sec, 1, g_fat_sec) != 0)
            return 0x0FFFFFFFU;
        uint32_t val = le32(g_fat_sec + boff) & 0x0FFFFFFFU;
        return (val >= 0x0FFFFFF8U) ? 0x0FFFFFFFU : val;
    } else {
        uint32_t off = clus * 2U;
        uint32_t sec = f->fat_lba + (off >> 9);
        uint32_t boff = off & 511U;
        if (blk_read(f->dev, sec, 1, g_fat_sec) != 0)
            return 0x0FFFFFFFU;
        uint16_t val = le16(g_fat_sec + boff);
        return (val >= 0xFFF8U) ? 0x0FFFFFFFU : (uint32_t)val;
    }
}

static void format_83_name(const uint8_t *raw, char *out)
{
    int pos = 0;
    int base_end = 8;
    while (base_end > 0 && raw[base_end - 1] == ' ')
        base_end--;
    for (int i = 0; i < base_end; i++)
        out[pos++] = to_lower((char)raw[i]);

    int ext_end = 3;
    while (ext_end > 0 && raw[8 + ext_end - 1] == ' ')
        ext_end--;
    if (ext_end > 0) {
        out[pos++] = '.';
        for (int i = 0; i < ext_end; i++)
            out[pos++] = to_lower((char)raw[8 + i]);
    }
    out[pos] = '\0';
}

static uint32_t icache_put(uint32_t first_clus, uint32_t size, uint16_t mode)
{
    for (uint32_t i = 0; i < FAT_ICACHE_SIZE; i++) {
        if (g_icache[i].used && g_icache[i].first_clus == first_clus &&
            g_icache[i].mode == mode) {
            g_icache[i].size = size;
            return i + 2U;
        }
    }
    static uint32_t next_slot = 0;
    uint32_t slot = next_slot++ % FAT_ICACHE_SIZE;
    g_icache[slot].used = true;
    g_icache[slot].first_clus = first_clus;
    g_icache[slot].size = size;
    g_icache[slot].mode = mode;
    return slot + 2U;
}

typedef struct {
    uint32_t first_clus;
    uint32_t size;
    uint8_t  attr;
} fat_entry_t;

/* Iterate directory entries; if target_name != NULL, match by name; else match by index */
static int fat_scan_dir(const fat_state_t *f, uint32_t dir_clus,
                        const char *target_name, uint32_t target_idx,
                        char *out_name, fat_entry_t *out_ent)
{
    uint32_t seen = 0;
    bool fixed_root = (!f->is_fat32 && dir_clus == 0);
    uint32_t cur_clus = dir_clus;
    uint32_t sec_idx = 0;

    for (;;) {
        uint32_t lba;
        if (fixed_root) {
            if (sec_idx >= f->root_secs)
                return -1;
            lba = f->root_lba + sec_idx++;
        } else {
            if (cur_clus < 2 || cur_clus >= 0x0FFFFFF8U)
                return -1;
            lba = clus_to_lba(f, cur_clus) + sec_idx++;
            if (sec_idx >= f->sec_per_clus) {
                sec_idx = 0;
                cur_clus = fat_next_clus(f, cur_clus);
            }
        }

        if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
            return -1;

        for (int i = 0; i < 16; i++) {
            const uint8_t *e = g_dir_sec + i * 32;
            if (e[0] == 0x00)
                return -1; /* end of directory */
            if (e[0] == 0xE5)
                continue;  /* deleted */
            uint8_t attr = e[11];
            if (attr == 0x0F || (attr & 0x08))
                continue;  /* LFN or volume label */

            char name[16];
            format_83_name(e, name);
            if (name[0] == '\0')
                continue;

            bool match = target_name ? str_ieq(name, target_name) : (seen == target_idx);
            if (match) {
                if (out_name)
                    kstrcpy(out_name, name);
                if (out_ent) {
                    uint32_t hi = f->is_fat32 ? (uint32_t)le16(e + 20) : 0U;
                    uint32_t lo = (uint32_t)le16(e + 26);
                    out_ent->first_clus = (hi << 16) | lo;
                    out_ent->size = le32(e + 28);
                    out_ent->attr = attr;
                }
                return 0;
            }
            seen++;
        }
    }
}

static int fat_resolve(const fat_state_t *f, const char *rel, fat_entry_t *out)
{
    uint32_t cur_clus = f->is_fat32 ? f->root_clus : 0U;
    out->first_clus = cur_clus;
    out->size = 0;
    out->attr = 0x10; /* directory */

    const char *p = rel;
    while (*p == '/')
        p++;
    if (*p == '\0')
        return 0;

    while (*p) {
        char comp[32];
        size_t len = 0;
        while (*p && *p != '/' && len < sizeof(comp) - 1)
            comp[len++] = *p++;
        comp[len] = '\0';
        while (*p && *p != '/')
            p++;
        while (*p == '/')
            p++;

        if (!(out->attr & 0x10))
            return -1;
        if (fat_scan_dir(f, out->first_clus, comp, 0, NULL, out) != 0)
            return -1;
    }
    return 0;
}

static bool try_parse_bpb(blk_dev_t *dev, uint32_t lba, fat_state_t *f)
{
    if (blk_read(dev, lba, 1, g_fat_sec) != 0)
        return false;
    if (g_fat_sec[510] != 0x55 || g_fat_sec[511] != 0xAA)
        return false;

    uint16_t bps = le16(g_fat_sec + 11);
    uint8_t spc = g_fat_sec[13];
    uint16_t rsvd = le16(g_fat_sec + 14);
    uint8_t nfats = g_fat_sec[16];
    if (bps != 512 || spc == 0 || (spc & (spc - 1)) != 0 || rsvd == 0 || nfats == 0)
        return false;

    uint16_t root_ents = le16(g_fat_sec + 17);
    uint32_t tot_sec = le16(g_fat_sec + 19);
    if (tot_sec == 0)
        tot_sec = le32(g_fat_sec + 32);
    uint32_t fat_sz = le16(g_fat_sec + 22);
    if (fat_sz == 0)
        fat_sz = le32(g_fat_sec + 36);
    if (tot_sec == 0 || fat_sz == 0)
        return false;

    uint32_t root_secs = ((uint32_t)root_ents * 32U + 511U) / 512U;
    uint32_t data_secs = tot_sec - (rsvd + nfats * fat_sz + root_secs);
    uint32_t clus_cnt = data_secs / spc;
    if (clus_cnt < 4085U)
        return false; /* skip FAT12 */

    kmemset(f, 0, sizeof(*f));
    f->dev = dev;
    f->part_lba = lba;
    f->is_fat32 = (clus_cnt >= 65525U);
    f->bytes_per_sec = bps;
    f->sec_per_clus = spc;
    f->rsvd_secs = rsvd;
    f->num_fats = nfats;
    f->root_ents = root_ents;
    f->total_secs = tot_sec;
    f->fat_secs = fat_sz;
    f->fat_lba = lba + rsvd;
    f->root_lba = f->fat_lba + nfats * fat_sz;
    f->root_secs = root_secs;
    f->data_lba = f->root_lba + root_secs;
    f->total_clus = clus_cnt;
    f->root_clus = f->is_fat32 ? le32(g_fat_sec + 44) : 0U;
    return true;
}

static int fat_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    if (!dev)
        return -1;
    kmemset(g_icache, 0, sizeof(g_icache));

    /* Try sector 0 directly (superfloppy / partition) */
    if (try_parse_bpb(dev, 0, &g_fat)) {
        mnt->fs_data = &g_fat;
        return 0;
    }

    /* Check MBR partition table at sector 0 */
    if (blk_read(dev, 0, 1, g_dir_sec) != 0)
        return -1;
    if (g_dir_sec[510] == 0x55 && g_dir_sec[511] == 0xAA) {
        for (int i = 0; i < 4; i++) {
            const uint8_t *pe = g_dir_sec + 446 + i * 16;
            uint8_t ptype = pe[4];
            uint32_t start = le32(pe + 8);
            if (ptype != 0 && start > 0 && try_parse_bpb(dev, start, &g_fat)) {
                mnt->fs_data = &g_fat;
                return 0;
            }
        }
    }
    return -1;
}

static int fat_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_entry_t e;
    if (fat_resolve(f, rel, &e) != 0)
        return -1;

    uint16_t mode = (e.attr & 0x10) ? (S_IFDIR | 0755U) : (S_IFREG | 0644U);
    st->ino = icache_put(e.first_clus, e.size, mode);
    st->mode = mode;
    st->links = 1;
    st->size = e.size;
    st->mtime = 0;
    return 0;
}

static int fat_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_entry_t dir;
    if (fat_resolve(f, rel, &dir) != 0 || !(dir.attr & 0x10))
        return -1;

    char name[16];
    fat_entry_t ent;
    if (fat_scan_dir(f, dir.first_clus, NULL, index, name, &ent) != 0)
        return -1;

    uint16_t mode = (ent.attr & 0x10) ? (S_IFDIR | 0755U) : (S_IFREG | 0644U);
    out->ino = icache_put(ent.first_clus, ent.size, mode);
    out->mode = mode;
    out->size = ent.size;
    out->mtime = 0;
    kstrncpy(out->name, name, VFS_MAX_NAME - 1);
    out->name[VFS_MAX_NAME - 1] = '\0';
    return 0;
}

static int fat_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    if (ino < 2 || ino >= FAT_ICACHE_SIZE + 2U)
        return -1;
    fat_icache_t *ic = &g_icache[ino - 2U];
    if (!ic->used)
        return -1;

    if (offset >= ic->size)
        return 0;
    if (offset + len > ic->size)
        len = ic->size - offset;

    uint32_t clus_bytes = (uint32_t)f->sec_per_clus * 512U;
    uint32_t skip_clus = offset / clus_bytes;
    uint32_t clus_off  = offset % clus_bytes;

    uint32_t clus = ic->first_clus;
    while (skip_clus-- && clus >= 2 && clus < 0x0FFFFFF8U)
        clus = fat_next_clus(f, clus);

    uint8_t *dst = (uint8_t *)buf;
    uint32_t done = 0;
    while (done < len && clus >= 2 && clus < 0x0FFFFFF8U) {
        uint32_t sec_in_c = clus_off >> 9;
        uint32_t boff     = clus_off & 511U;
        uint32_t chunk    = 512U - boff;
        if (chunk > len - done)
            chunk = len - done;

        if (blk_read(f->dev, clus_to_lba(f, clus) + sec_in_c, 1, g_dir_sec) != 0)
            break;
        kmemcpy(dst + done, g_dir_sec + boff, chunk);
        done += chunk;
        clus_off += chunk;
        if (clus_off >= clus_bytes) {
            clus_off = 0;
            clus = fat_next_clus(f, clus);
        }
    }
    return (int)done;
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int fat_set_entry(fat_state_t *f, uint32_t clus, uint32_t val)
{
    for (uint8_t n = 0; n < f->num_fats; n++) {
        uint32_t fat_lba = f->fat_lba + n * f->fat_secs;
        if (f->is_fat32) {
            uint32_t off = clus * 4U;
            uint32_t sec = fat_lba + (off >> 9);
            uint32_t boff = off & 511U;
            if (blk_read(f->dev, sec, 1, g_fat_sec) != 0)
                return -1;
            uint32_t cur = le32(g_fat_sec + boff);
            put_le32(g_fat_sec + boff, (cur & 0xF0000000U) | (val & 0x0FFFFFFFU));
            if (blk_write(f->dev, sec, 1, g_fat_sec) != 0)
                return -1;
        } else {
            uint32_t off = clus * 2U;
            uint32_t sec = fat_lba + (off >> 9);
            uint32_t boff = off & 511U;
            if (blk_read(f->dev, sec, 1, g_fat_sec) != 0)
                return -1;
            put_le16(g_fat_sec + boff, (uint16_t)val);
            if (blk_write(f->dev, sec, 1, g_fat_sec) != 0)
                return -1;
        }
    }
    return 0;
}

static uint32_t fat_alloc_clus(fat_state_t *f)
{
    uint32_t eoc = f->is_fat32 ? 0x0FFFFFFFU : 0xFFFFU;
    for (uint32_t c = 2; c < f->total_clus + 2U; c++) {
        uint32_t nxt = fat_next_clus(f, c);
        /* free clusters read as 0 */
        uint32_t raw;
        if (f->is_fat32) {
            uint32_t off = c * 4U;
            if (blk_read(f->dev, f->fat_lba + (off >> 9), 1, g_fat_sec) != 0)
                return 0;
            raw = le32(g_fat_sec + (off & 511U)) & 0x0FFFFFFFU;
        } else {
            uint32_t off = c * 2U;
            if (blk_read(f->dev, f->fat_lba + (off >> 9), 1, g_fat_sec) != 0)
                return 0;
            raw = le16(g_fat_sec + (off & 511U));
        }
        if (raw == 0) {
            if (fat_set_entry(f, c, eoc) != 0)
                return 0;
            uint32_t lba = clus_to_lba(f, c);
            kmemset(g_dir_sec, 0, 512);
            for (uint8_t s = 0; s < f->sec_per_clus; s++)
                blk_write(f->dev, lba + s, 1, g_dir_sec);
            (void)nxt;
            return c;
        }
    }
    return 0;
}

static void fat_free_chain(fat_state_t *f, uint32_t clus)
{
    while (clus >= 2 && clus < 0x0FFFFFF8U) {
        uint32_t nxt = fat_next_clus(f, clus);
        fat_set_entry(f, clus, 0);
        clus = nxt;
    }
}

static int name_to_83(const char *name, uint8_t out[11])
{
    kmemset(out, ' ', 11);
    int i = 0, o = 0;
    while (name[i] && name[i] != '.' && o < 8) {
        char c = name[i++];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        out[o++] = (uint8_t)c;
    }
    while (name[i] && name[i] != '.')
        i++;
    if (name[i] == '.') {
        i++;
        o = 8;
        while (name[i] && o < 11) {
            char c = name[i++];
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 'a' + 'A');
            out[o++] = (uint8_t)c;
        }
    }
    return out[0] != ' ' ? 0 : -1;
}

static int fat_find_dirent_slot(fat_state_t *f, uint32_t dir_clus,
                                const char *name, uint32_t *lba_out, int *idx_out,
                                int want_free)
{
    bool fixed_root = (!f->is_fat32 && dir_clus == 0);
    uint32_t cur_clus = dir_clus;
    uint32_t sec_idx = 0;
    uint8_t want[11];
    if (name && name_to_83(name, want) != 0)
        return -1;

    for (;;) {
        uint32_t lba;
        if (fixed_root) {
            if (sec_idx >= f->root_secs)
                return -1;
            lba = f->root_lba + sec_idx++;
        } else {
            if (cur_clus < 2 || cur_clus >= 0x0FFFFFF8U)
                return -1;
            lba = clus_to_lba(f, cur_clus) + sec_idx++;
            if (sec_idx >= f->sec_per_clus) {
                sec_idx = 0;
                cur_clus = fat_next_clus(f, cur_clus);
            }
        }
        if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
            return -1;
        for (int i = 0; i < 16; i++) {
            uint8_t *e = g_dir_sec + i * 32;
            if (want_free) {
                if (e[0] == 0x00 || e[0] == 0xE5) {
                    *lba_out = lba;
                    *idx_out = i;
                    return 0;
                }
            } else if (e[0] != 0x00 && e[0] != 0xE5 && e[11] != 0x0F) {
                if (kmemcmp(e, want, 11) == 0) {
                    *lba_out = lba;
                    *idx_out = i;
                    return 0;
                }
            }
            if (e[0] == 0x00 && !want_free)
                return -1;
        }
    }
}

static int fat_update_size(fat_state_t *f, uint32_t first_clus, uint32_t size)
{
    /* Best-effort: scan icache and rewrite matching directory entries by walking root only is incomplete.
     * Update icache; directory size is refreshed on next create/stat of that name via icache. */
    for (uint32_t i = 0; i < FAT_ICACHE_SIZE; i++) {
        if (g_icache[i].used && g_icache[i].first_clus == first_clus)
            g_icache[i].size = size;
    }
    (void)f;
    return 0;
}

static int fat_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    if (ino < 2 || ino >= FAT_ICACHE_SIZE + 2U)
        return -1;
    fat_icache_t *ic = &g_icache[ino - 2U];
    if (!ic->used)
        return -1;

    uint32_t clus_bytes = (uint32_t)f->sec_per_clus * 512U;
    if (ic->first_clus < 2) {
        uint32_t nc = fat_alloc_clus(f);
        if (!nc)
            return -1;
        ic->first_clus = nc;
    }

    const uint8_t *src = (const uint8_t *)buf;
    uint32_t done = 0;
    while (done < len) {
        uint32_t pos = offset + done;
        uint32_t skip = pos / clus_bytes;
        uint32_t clus_off = pos % clus_bytes;
        uint32_t clus = ic->first_clus;
        uint32_t prev = 0;
        while (skip--) {
            uint32_t nxt = fat_next_clus(f, clus);
            if (nxt >= 0x0FFFFFF8U) {
                nxt = fat_alloc_clus(f);
                if (!nxt)
                    return done ? (int)done : -1;
                fat_set_entry(f, clus, nxt);
            }
            prev = clus;
            clus = nxt;
        }
        (void)prev;
        uint32_t sec_in_c = clus_off >> 9;
        uint32_t boff = clus_off & 511U;
        uint32_t chunk = 512U - boff;
        if (chunk > len - done)
            chunk = len - done;
        uint32_t lba = clus_to_lba(f, clus) + sec_in_c;
        if (boff != 0 || chunk != 512U) {
            if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
                break;
        }
        kmemcpy(g_dir_sec + boff, src + done, chunk);
        if (blk_write(f->dev, lba, 1, g_dir_sec) != 0)
            break;
        done += chunk;
    }
    if (offset + done > ic->size)
        ic->size = offset + done;
    fat_update_size(f, ic->first_clus, ic->size);
    return (int)done;
}

static int fat_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    if (ino < 2 || ino >= FAT_ICACHE_SIZE + 2U)
        return -1;
    fat_icache_t *ic = &g_icache[ino - 2U];
    if (!ic->used)
        return -1;
    if (new_size == 0 && ic->first_clus >= 2) {
        fat_free_chain(f, ic->first_clus);
        ic->first_clus = 0;
    }
    ic->size = new_size;
    return 0;
}

static int fat_split_parent(fat_state_t *f, const char *rel, uint32_t *dir_clus, char *leaf)
{
    char copy[VFS_MAX_PATH];
    kstrncpy(copy, rel, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    size_t len = kstrlen(copy);
    while (len > 1 && copy[len - 1] == '/')
        copy[--len] = '\0';
    char *slash = kstrrchr(copy, '/');
    fat_entry_t parent;
    if (!slash) {
        *dir_clus = f->is_fat32 ? f->root_clus : 0U;
        kstrncpy(leaf, copy, 27);
        leaf[27] = '\0';
        return leaf[0] ? 0 : -1;
    }
    kstrncpy(leaf, slash + 1, 27);
    leaf[27] = '\0';
    if (slash == copy) {
        *dir_clus = f->is_fat32 ? f->root_clus : 0U;
        return 0;
    }
    *slash = '\0';
    if (fat_resolve(f, copy, &parent) != 0 || !(parent.attr & 0x10))
        return -1;
    *dir_clus = parent.first_clus;
    return 0;
}

static int fat_create(vfs_mount_t *mnt, const char *rel, uint16_t mode, uint32_t *out_ino)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    uint32_t dir_clus = 0;
    char leaf[28];
    if (fat_split_parent(f, rel, &dir_clus, leaf) != 0)
        return -1;
    fat_entry_t existing;
    char parent_path[VFS_MAX_PATH];
    (void)parent_path;
    uint32_t lba = 0;
    int idx = 0;
    if (fat_find_dirent_slot(f, dir_clus, leaf, &lba, &idx, 0) == 0)
        return -1;
    if (fat_find_dirent_slot(f, dir_clus, NULL, &lba, &idx, 1) != 0)
        return -1;
    if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
        return -1;
    uint8_t *e = g_dir_sec + idx * 32;
    kmemset(e, 0, 32);
    if (name_to_83(leaf, e) != 0)
        return -1;
    uint32_t clus = 0;
    if (mode & S_IFDIR) {
        clus = fat_alloc_clus(f);
        if (!clus)
            return -1;
        e[11] = 0x10;
    } else {
        e[11] = 0x20;
    }
    if (f->is_fat32)
        put_le16(e + 20, (uint16_t)(clus >> 16));
    put_le16(e + 26, (uint16_t)clus);
    put_le32(e + 28, 0);
    if (blk_write(f->dev, lba, 1, g_dir_sec) != 0)
        return -1;
    if (out_ino)
        *out_ino = icache_put(clus, 0, mode);
    (void)existing;
    return 0;
}

static int fat_unlink(vfs_mount_t *mnt, const char *rel)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    uint32_t dir_clus = 0;
    char leaf[28];
    if (fat_split_parent(f, rel, &dir_clus, leaf) != 0)
        return -1;
    uint32_t lba = 0;
    int idx = 0;
    if (fat_find_dirent_slot(f, dir_clus, leaf, &lba, &idx, 0) != 0)
        return -1;
    if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
        return -1;
    uint8_t *e = g_dir_sec + idx * 32;
    uint32_t hi = f->is_fat32 ? (uint32_t)le16(e + 20) : 0U;
    uint32_t clus = (hi << 16) | (uint32_t)le16(e + 26);
    e[0] = 0xE5;
    if (blk_write(f->dev, lba, 1, g_dir_sec) != 0)
        return -1;
    if (clus >= 2)
        fat_free_chain(f, clus);
    return 0;
}

static int fat_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->fs_name, f->is_fat32 ? "fat32" : "fat16");
    out->total_blocks = f->total_secs;
    out->free_blocks = 0;
    out->block_size = 512;
    return 0;
}

const fs_ops_t fat_ops = {
    .name     = "fat",
    .mount    = fat_mount,
    .umount   = NULL,
    .stat     = fat_stat,
    .readdir  = fat_readdir,
    .read     = fat_read,
    .write    = fat_write,
    .create   = fat_create,
    .truncate = fat_truncate,
    .unlink   = fat_unlink,
    .rename   = NULL,
    .rmdir    = NULL,
    .chmod    = NULL,
    .symlink  = NULL,
    .readlink = NULL,
    .statfs   = fat_statfs,
};
