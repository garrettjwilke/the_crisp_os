/*
 * the crisp kernel — FAT16 / FAT32 filesystem driver (for /mnt host sharing)
 *
 * Handles both MBR-partitioned SCSI disks and superfloppy FAT volumes.
 * Supports stat, readdir, read, write, create, unlink, and statfs.
 */
#include "crisp.h"
#include "vfs.h"
#include "proc.h"
#include "kstring.h"
#include "kalloc.h"
#include "floppy.h"
#include "blk.h"

typedef struct {
    blk_dev_t *dev;
    uint32_t   part_lba;
    bool       is_fat32;
    bool       is_fat12;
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
    uint32_t   fsinfo_lba;    /* FAT32 FSInfo sector LBA (0 if none) */
    uint32_t   free_clus;     /* cached free cluster count, 0xFFFFFFFF = unknown */
} fat_state_t;

/* Synthetic inode encoding: we keep a cache of resolved FAT entries.
 * Open files pin their slot so later lookups cannot recycle a live inode.
 * Large files also keep a FatFs-style cluster fragment map for O(1) seeks. */
#define FAT_MAX_VOLS        4
#define FAT_ICACHE_SIZE     48
#define FAT_FASTSEEK_MIN    (64U * 1024U)
#define FAT_CLMT_MAX        1024U
typedef struct {
    bool         used;
    uint16_t     refs;
    fat_state_t *vol;
    uint32_t     first_clus;
    uint32_t     size;
    uint32_t     mtime;       /* last written Unix timestamp (1-sec resolution) */
    uint16_t     mode;
    uint32_t     entry_lba;   /* directory entry to update when the file grows */
    uint16_t     entry_idx;
    uint32_t    *clmt;
    uint32_t     clmt_step;   /* 0 = exact run-length CLMT, >0 = checkpoint stride */
    uint32_t     clmt_cnt;    /* number of checkpoint entries when clmt_step > 0 */
} fat_icache_t;

static fat_state_t  g_fats[FAT_MAX_VOLS];
static fat_icache_t g_icache[FAT_ICACHE_SIZE];
static uint8_t      g_fat_sec[512];
static uint8_t      g_dir_sec[512];
static uint8_t      g_fat_cache[512];
static blk_dev_t   *g_fat_cache_dev;
static uint32_t     g_fat_cache_sec;

static void fat_cache_invalidate(void)
{
    g_fat_cache_dev = NULL;
}

static int fat_cache_read(blk_dev_t *dev, uint32_t sec)
{
    if (g_fat_cache_dev == dev && g_fat_cache_sec == sec)
        return 0;
    if (blk_read(dev, sec, 1, g_fat_cache) != 0) {
        g_fat_cache_dev = NULL;
        return -1;
    }
    g_fat_cache_dev = dev;
    g_fat_cache_sec = sec;
    return 0;
}

static uint32_t fat_alloc_clus(fat_state_t *f);
static int fat_set_entry(fat_state_t *f, uint32_t clus, uint32_t val);

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int fat_is_leap(uint32_t y)
{
    return (y % 4U == 0U && (y % 100U != 0U || y % 400U == 0U));
}

static uint32_t fat_month_days(uint32_t y, uint32_t m)
{
    static const uint8_t md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1U || m > 12U)
        return 30U;
    if (m == 2U && fat_is_leap(y))
        return 29U;
    return md[m - 1U];
}

static void unix_to_dos_dt(uint32_t ts, uint16_t *dos_date, uint16_t *dos_time)
{
    uint32_t days, rem, year = 1970U, month = 1U, day;
    uint32_t hour, min, sec;

    /* Clamp pre-1980 timestamps to 1980-01-01 + time-of-day so mtime still advances. */
    if (ts < 315532800U) {
        rem = ts % 86400U;
        year = 1980U;
        month = 1U;
        day = 1U;
    } else {
        days = ts / 86400U;
        rem  = ts % 86400U;
        for (;;) {
            uint32_t yd = fat_is_leap(year) ? 366U : 365U;
            if (days < yd)
                break;
            days -= yd;
            year++;
        }
        while (month <= 12U) {
            uint32_t md = fat_month_days(year, month);
            if (days < md)
                break;
            days -= md;
            month++;
        }
        day = days + 1U;
        if (year > 2107U) {
            year = 2107U;
            month = 12U;
            day = 31U;
        }
    }
    hour = rem / 3600U;
    min  = (rem % 3600U) / 60U;
    sec  = rem % 60U;
    *dos_date = (uint16_t)(((year - 1980U) << 9) | (month << 5) | day);
    *dos_time = (uint16_t)((hour << 11) | (min << 5) | (sec >> 1));
}

static uint32_t dos_dt_to_unix(uint16_t dos_date, uint16_t dos_time)
{
    uint32_t year, month, day, hour, min, sec, days = 0U, y, m;

    if (dos_date == 0U && dos_time == 0U)
        return 0U;
    year  = ((uint32_t)(dos_date >> 9) & 0x7FU) + 1980U;
    month = (uint32_t)(dos_date >> 5) & 0x0FU;
    day   = (uint32_t)dos_date & 0x1FU;
    if (month < 1U || month > 12U || day < 1U || day > 31U)
        return 0U;
    hour = (uint32_t)(dos_time >> 11) & 0x1FU;
    min  = (uint32_t)(dos_time >> 5) & 0x3FU;
    sec  = ((uint32_t)dos_time & 0x1FU) * 2U;

    for (y = 1970U; y < year; y++)
        days += fat_is_leap(y) ? 366U : 365U;
    for (m = 1U; m < month; m++)
        days += fat_month_days(year, m);
    days += (day - 1U);
    return days * 86400U + hour * 3600U + min * 60U + sec;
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

static uint32_t fat12_get(const fat_state_t *f, uint32_t clus)
{
    uint32_t off = clus + (clus / 2U);
    uint32_t sec = f->fat_lba + (off >> 9);
    uint32_t boff = off & 511U;
    uint8_t b0, b1;
    uint16_t val;

    if (blk_read(f->dev, sec, 1, g_fat_sec) != 0)
        return 0x0FFF;
    b0 = g_fat_sec[boff];
    if (boff == 511U) {
        if (blk_read(f->dev, sec + 1U, 1, g_fat_sec) != 0)
            return 0x0FFF;
        b1 = g_fat_sec[0];
    } else {
        b1 = g_fat_sec[boff + 1U];
    }
    val = (uint16_t)b0 | ((uint16_t)b1 << 8);
    if (clus & 1U)
        val >>= 4;
    else
        val &= 0x0FFF;
    return val;
}

static uint32_t fat_next_clus(const fat_state_t *f, uint32_t clus)
{
    if (f->is_fat12) {
        uint32_t val = fat12_get(f, clus);
        return (val >= 0x0FF8U) ? 0x0FFFFFFFU : val;
    }
    if (f->is_fat32) {
        uint32_t off = clus * 4U;
        uint32_t sec = f->fat_lba + (off >> 9);
        uint32_t boff = off & 511U;
        if (fat_cache_read(f->dev, sec) != 0)
            return 0x0FFFFFFFU;
        uint32_t val = le32(g_fat_cache + boff) & 0x0FFFFFFFU;
        return (val >= 0x0FFFFFF8U) ? 0x0FFFFFFFU : val;
    } else {
        uint32_t off = clus * 2U;
        uint32_t sec = f->fat_lba + (off >> 9);
        uint32_t boff = off & 511U;
        if (fat_cache_read(f->dev, sec) != 0)
            return 0x0FFFFFFFU;
        uint16_t val = le16(g_fat_cache + boff);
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

static void icache_drop_clmt(fat_icache_t *ic)
{
    if (ic->clmt) {
        kfree(ic->clmt);
        ic->clmt = NULL;
    }
    ic->clmt_step = 0;
    ic->clmt_cnt = 0;
}

static uint32_t icache_put_at(fat_state_t *vol, uint32_t first_clus, uint32_t size,
                              uint16_t mode, uint32_t entry_lba, uint16_t entry_idx)
{
    static uint32_t next_slot = 0;
    uint32_t i;
    uint32_t slot;

    for (i = 0; i < FAT_ICACHE_SIZE; i++) {
        /* Files are identified by their volume + directory entry, because every
         * empty file has cluster 0. */
        if (g_icache[i].used && g_icache[i].vol == vol &&
            (entry_lba ? (g_icache[i].entry_lba == entry_lba && g_icache[i].entry_idx == entry_idx)
                       : (!g_icache[i].entry_lba && g_icache[i].first_clus == first_clus &&
                          g_icache[i].mode == mode))) {
            if (g_icache[i].first_clus != first_clus)
                icache_drop_clmt(&g_icache[i]);
            g_icache[i].first_clus = first_clus;
            g_icache[i].mode = mode;
            g_icache[i].size = size;
            return i + 2U;
        }
    }
    for (i = 0; i < FAT_ICACHE_SIZE; i++) {
        slot = (next_slot + i) % FAT_ICACHE_SIZE;
        if (!g_icache[slot].used || g_icache[slot].refs == 0) {
            next_slot = (slot + 1U) % FAT_ICACHE_SIZE;
            icache_drop_clmt(&g_icache[slot]);
            g_icache[slot].used = true;
            g_icache[slot].refs = 0;
            g_icache[slot].vol = vol;
            g_icache[slot].first_clus = first_clus;
            g_icache[slot].size = size;
            g_icache[slot].mtime = 0;
            g_icache[slot].mode = mode;
            g_icache[slot].entry_lba = entry_lba;
            g_icache[slot].entry_idx = entry_idx;
            g_icache[slot].clmt = NULL;
            return slot + 2U;
        }
    }
    return 0;
}

static fat_icache_t *icache_get(uint32_t ino)
{
    fat_icache_t *ic;
    if (ino < 2 || ino >= FAT_ICACHE_SIZE + 2U)
        return NULL;
    ic = &g_icache[ino - 2U];
    return ic->used ? ic : NULL;
}

static int fat_build_clmt(fat_state_t *f, fat_icache_t *ic)
{
    uint32_t *tbl;
    uint32_t tlen = FAT_CLMT_MAX;
    uint32_t ulen = 2;
    uint32_t cl;
    uint32_t *out;

    icache_drop_clmt(ic);
    if (ic->size < FAT_FASTSEEK_MIN || ic->first_clus < 2)
        return 0;
    tbl = (uint32_t *)kmalloc(FAT_CLMT_MAX * sizeof(uint32_t));
    if (!tbl)
        return -1;
    out = tbl + 1;
    cl = ic->first_clus;
    do {
        uint32_t tcl = cl;
        uint32_t ncl = 0;
        uint32_t pcl;
        ulen += 2;
        do {
            pcl = cl;
            ncl++;
            cl = fat_next_clus(f, cl);
        } while (cl == pcl + 1U);
        if (ulen <= tlen) {
            *out++ = ncl;
            *out++ = tcl;
        }
    } while (cl >= 2 && cl < 0x0FFFFFF8U);
    tbl[0] = ulen;
    if (ulen <= tlen) {
        *out = 0;
        if (ulen < tlen) {
            uint32_t *shrunk = (uint32_t *)kmalloc(ulen * sizeof(uint32_t));
            if (shrunk) {
                kmemcpy(shrunk, tbl, ulen * sizeof(uint32_t));
                kfree(tbl);
                tbl = shrunk;
            }
        }
        ic->clmt = tbl;
        ic->clmt_step = 0;
        ic->clmt_cnt = 0;
        return 0;
    }

    /* Fragmented large file (>510 extents): fall back to a 512-entry
     * checkpoint table in the same buffer so random seeks stay fast. */
    {
        uint32_t clus_bytes = (uint32_t)f->sec_per_clus * 512U;
        uint32_t total_clus = clus_bytes ? ((ic->size + clus_bytes - 1U) / clus_bytes) : 0U;
        uint32_t max_ck = 512U;
        uint32_t step = (total_clus / max_ck) + 1U;
        uint32_t pos = 0, cnt = 0, rem = 0;

        cl = ic->first_clus;
        while (cl >= 2 && cl < 0x0FFFFFF8U && cnt < max_ck) {
            if (rem == 0) {
                tbl[cnt++] = cl;
                rem = step;
            }
            rem--;
            pos++;
            cl = fat_next_clus(f, cl);
        }
        (void)pos;
        if (cnt > 0) {
            ic->clmt = tbl;
            ic->clmt_step = step;
            ic->clmt_cnt = cnt;
            return 0;
        }
    }
    kfree(tbl);
    return -1;
}

static uint32_t fat_clmt_clus(const fat_icache_t *ic, uint32_t skip_clus)
{
    const uint32_t *tbl;
    uint32_t cl = skip_clus;
    if (!ic->clmt)
        return 0;
    tbl = ic->clmt + 1;
    for (;;) {
        uint32_t ncl = *tbl++;
        if (ncl == 0)
            return 0;
        if (cl < ncl)
            return cl + *tbl;
        cl -= ncl;
        tbl++;
    }
}

static uint32_t fat_file_clus(fat_state_t *f, fat_icache_t *ic, uint32_t skip_clus)
{
    uint32_t clus;
    if (ic->clmt) {
        if (ic->clmt_step == 0) {
            clus = fat_clmt_clus(ic, skip_clus);
            if (clus >= 2)
                return clus;
        } else if (ic->clmt_cnt > 0) {
            uint32_t ck = skip_clus / ic->clmt_step;
            if (ck >= ic->clmt_cnt)
                ck = ic->clmt_cnt - 1U;
            clus = ic->clmt[ck];
            skip_clus -= ck * ic->clmt_step;
            while (skip_clus-- && clus >= 2 && clus < 0x0FFFFFF8U)
                clus = fat_next_clus(f, clus);
            return clus;
        }
    }
    clus = ic->first_clus;
    while (skip_clus-- && clus >= 2 && clus < 0x0FFFFFF8U)
        clus = fat_next_clus(f, clus);
    return clus;
}

static int fat_retain(vfs_mount_t *mnt, uint32_t ino)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_icache_t *ic = icache_get(ino);
    if (!ic)
        return -1;
    ic->refs++;
    if (!ic->clmt && ic->size >= FAT_FASTSEEK_MIN)
        (void)fat_build_clmt(f, ic);
    return 0;
}

static void fat_release(vfs_mount_t *mnt, uint32_t ino)
{
    fat_icache_t *ic = icache_get(ino);
    (void)mnt;
    if (!ic || ic->refs == 0)
        return;
    ic->refs--;
    if (ic->refs == 0)
        icache_drop_clmt(ic);
}

typedef struct {
    uint32_t first_clus;
    uint32_t size;
    uint32_t mtime;
    uint8_t  attr;
    uint32_t lba;
    int      idx;
} fat_entry_t;

static uint8_t fat_lfn_checksum(const uint8_t *sfn)
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1U) ? 0x80U : 0U) + (sum >> 1) + sfn[i]);
    return sum;
}

static void fat_lfn_put(char *dst, int seq, const uint8_t *e)
{
    static const uint8_t off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    int base = (seq - 1) * 13;
    for (int i = 0; i < 13; i++) {
        uint16_t ch = (uint16_t)e[off[i]] | ((uint16_t)e[off[i] + 1] << 8);
        int pos = base + i;
        if (pos >= VFS_MAX_NAME - 1)
            break;
        if (ch == 0x0000U || ch == 0xFFFFU) {
            dst[pos] = '\0';
            return;
        }
        dst[pos] = (ch < 128U) ? (char)ch : '?';
    }
}

static int fat_dir_lba(fat_state_t *f, uint32_t dir_clus, uint32_t slot, uint32_t *lba_out, int *idx_out)
{
    uint32_t sec = slot / 16U;
    int idx = (int)(slot % 16U);
    bool fixed_root = (!f->is_fat32 && dir_clus == 0);
    if (fixed_root) {
        if (sec >= f->root_secs)
            return -1;
        *lba_out = f->root_lba + sec;
        *idx_out = idx;
        return 0;
    }
    uint32_t cur = dir_clus;
    uint32_t skip = sec / f->sec_per_clus;
    uint32_t sec_idx = sec % f->sec_per_clus;
    while (skip--) {
        cur = fat_next_clus(f, cur);
        if (cur < 2 || cur >= 0x0FFFFFF8U)
            return -1;
    }
    if (cur < 2 || cur >= 0x0FFFFFF8U)
        return -1;
    *lba_out = clus_to_lba(f, cur) + sec_idx;
    *idx_out = idx;
    return 0;
}

static int fat_dir_grow(fat_state_t *f, uint32_t dir_clus)
{
    uint32_t cur;
    uint32_t nc;
    if (!f->is_fat32 && dir_clus == 0)
        return -1;
    cur = dir_clus;
    for (;;) {
        uint32_t nxt = fat_next_clus(f, cur);
        if (nxt < 2 || nxt >= 0x0FFFFFF8U)
            break;
        cur = nxt;
    }
    nc = fat_alloc_clus(f);
    if (!nc)
        return -1;
    return fat_set_entry(f, cur, nc);
}

/* Iterate directory entries; if target_name != NULL, match by name; else match by index */
/* Remember where the entry lives so its size can be written back. */
static void entry_loc(const fat_state_t *f, const uint8_t *e, uint32_t lba, int idx, fat_entry_t *out)
{
    uint32_t hi = f->is_fat32 ? (uint32_t)le16(e + 20) : 0U;
    out->first_clus = (hi << 16) | (uint32_t)le16(e + 26);
    out->size = le32(e + 28);
    out->mtime = dos_dt_to_unix(le16(e + 24), le16(e + 22));
    out->attr = e[11];
    out->lba = (e[11] & 0x10) ? 0U : lba;
    out->idx = idx;
}

static int fat_scan_dir(fat_state_t *f, uint32_t dir_clus,
                        const char *target_name, uint32_t target_idx,
                        char *out_name, fat_entry_t *out_ent)
{
    uint32_t seen = 0;
    uint32_t slot = 0;
    char lfn[VFS_MAX_NAME];
    uint8_t lfn_sum = 0;
    int lfn_expect = 0;
    int lfn_ok = 0;

    uint32_t last_lba = 0xFFFFFFFFU;

    kmemset(lfn, 0, sizeof(lfn));

    for (;;) {
        uint32_t lba;
        int idx;
        const uint8_t *e;
        if (fat_dir_lba(f, dir_clus, slot, &lba, &idx) != 0)
            return -1;
        if (lba != last_lba) {
            if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
                return -1;
            last_lba = lba;
        }
        e = g_dir_sec + idx * 32;
        slot++;

        if (e[0] == 0x00)
            return -1;
        if (e[0] == 0xE5) {
            lfn_ok = 0;
            lfn_expect = 0;
            continue;
        }
        if (e[11] == 0x0F) {
            int seq = e[0] & 0x1F;
            if (seq < 1 || seq > 20) {
                lfn_ok = 0;
                lfn_expect = 0;
                continue;
            }
            if (e[0] & 0x40) {
                kmemset(lfn, 0, sizeof(lfn));
                lfn_sum = e[13];
                lfn_expect = seq;
                lfn_ok = 1;
            }
            if (!lfn_ok || seq != lfn_expect || e[13] != lfn_sum) {
                lfn_ok = 0;
                lfn_expect = 0;
                continue;
            }
            fat_lfn_put(lfn, seq, e);
            lfn_expect = seq - 1;
            continue;
        }
        if (e[11] & 0x08) {
            lfn_ok = 0;
            lfn_expect = 0;
            continue;
        }

        char name[VFS_MAX_NAME];
        if (lfn_ok && lfn_expect == 0 && lfn[0] && fat_lfn_checksum(e) == lfn_sum)
            kstrncpy(name, lfn, VFS_MAX_NAME - 1);
        else
            format_83_name(e, name);
        name[VFS_MAX_NAME - 1] = '\0';
        lfn_ok = 0;
        lfn_expect = 0;
        if (name[0] == '\0')
            continue;

        {
            char shortn[16];
            format_83_name(e, shortn);
            bool match = target_name ? (str_ieq(name, target_name) || str_ieq(shortn, target_name))
                                     : (seen == target_idx);
            if (match) {
                if (out_name)
                    kstrcpy(out_name, name);
                if (out_ent)
                    entry_loc(f, e, lba, idx, out_ent);
                return 0;
            }
        }
        seen++;
    }
}

static int fat_resolve(fat_state_t *f, const char *rel, fat_entry_t *out)
{
    uint32_t cur_clus = f->is_fat32 ? f->root_clus : 0U;
    out->first_clus = cur_clus;
    out->size = 0;
    out->mtime = 0;
    out->attr = 0x10; /* directory */
    out->lba = 0;
    out->idx = 0;

    const char *p = rel;
    while (*p == '/')
        p++;
    if (*p == '\0')
        return 0;

    while (*p) {
        char comp[VFS_MAX_NAME];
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
    if (clus_cnt < 2U)
        return false;

    kmemset(f, 0, sizeof(*f));
    f->dev = dev;
    f->part_lba = lba;
    f->is_fat12 = (clus_cnt < 4085U);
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
    f->fsinfo_lba = 0U;
    f->free_clus = 0xFFFFFFFFU;
    if (f->is_fat32) {
        uint16_t fsi_sec = le16(g_fat_sec + 48);
        if (fsi_sec > 0U && fsi_sec < rsvd) {
            f->fsinfo_lba = lba + fsi_sec;
            if (blk_read(dev, f->fsinfo_lba, 1, g_dir_sec) == 0 &&
                le32(g_dir_sec + 0) == 0x41615252U &&
                le32(g_dir_sec + 484) == 0x61417272U &&
                le32(g_dir_sec + 508) == 0xAA550000U) {
                uint32_t fc = le32(g_dir_sec + 488);
                if (fc <= f->total_clus)
                    f->free_clus = fc;
            }
        }
    }
    return true;
}

static int fat_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    fat_state_t tmp;
    fat_state_t *slot = NULL;

    if (!dev)
        return -1;

    /* Find a free volume slot (or reuse the existing slot for this device). */
    for (int s = 0; s < FAT_MAX_VOLS; s++) {
        bool in_use = false;
        for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (m && m->fs_data == &g_fats[s]) {
                if (m->dev == dev) {
                    slot = &g_fats[s];
                    break;
                }
                in_use = true;
            }
        }
        if (slot)
            break;
        if (!in_use) {
            slot = &g_fats[s];
            break;
        }
    }
    if (!slot) {
        kprintf("fat: max %d volumes already mounted\n", FAT_MAX_VOLS);
        return -1;
    }

    for (uint32_t i = 0; i < FAT_ICACHE_SIZE; i++) {
        if (g_icache[i].used && g_icache[i].vol == slot) {
            icache_drop_clmt(&g_icache[i]);
            kmemset(&g_icache[i], 0, sizeof(g_icache[i]));
        }
    }
    fat_cache_invalidate();

    /* Try sector 0 directly (superfloppy / partition) */
    if (try_parse_bpb(dev, 0, &tmp)) {
        *slot = tmp;
        mnt->fs_data = slot;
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
            if (ptype != 0 && start > 0 && try_parse_bpb(dev, start, &tmp)) {
                *slot = tmp;
                mnt->fs_data = slot;
                return 0;
            }
        }
    }
    return -1;
}

static void fat_put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v);

static int fat_format(blk_dev_t *dev, const char *label)
{
    uint8_t sec[512];
    uint32_t total, i, fat_secs, root_ents, root_secs, spc, rsvd;
    int fat12;

    if (!dev || dev->num_sectors < 64)
        return -1;
    total = dev->num_sectors;
    fat12 = (total <= 2880U);
    rsvd = 1;
    root_ents = fat12 ? 224U : 512U;
    root_secs = (root_ents * 32U + 511U) / 512U;
    spc = fat12 ? 1U : 4U;
    fat_secs = fat12 ? 9U : 32U;
    if (total > 65535U)
        fat_secs = 64U;

    kmemset(sec, 0, 512);
    if (dev->scsi_id == 0xFF) {
        uint32_t meta = rsvd + fat_secs * 2U + root_secs;
        if (meta > total)
            meta = total;
        for (i = 0; i < meta; i++) {
            if (blk_write(dev, i, 1, sec) != 0)
                return -1;
        }
    } else {
        for (i = 0; i < total; i++) {
            if (blk_write(dev, i, 1, sec) != 0)
                return -1;
        }
    }
    kmemset(sec, 0, 512);
    sec[0] = 0xEB; sec[1] = 0x3C; sec[2] = 0x90;
    kmemcpy(sec + 3, "CRISP   ", 8);
    fat_put_le16(sec + 11, 512);
    sec[13] = (uint8_t)spc;
    fat_put_le16(sec + 14, (uint16_t)rsvd);
    sec[16] = 2;
    fat_put_le16(sec + 17, (uint16_t)root_ents);
    if (total < 65536U)
        fat_put_le16(sec + 19, (uint16_t)total);
    else
        put_le32(sec + 32, total);
    sec[21] = 0xF8;
    fat_put_le16(sec + 22, (uint16_t)fat_secs);
    fat_put_le16(sec + 24, 18);
    fat_put_le16(sec + 26, 2);
    sec[38] = 0x29;
    put_le32(sec + 39, 0x43524953);
    kmemcpy(sec + 43, "NO NAME    ", 11);
    if (label && label[0]) {
        uint32_t n = 0;
        kmemcpy(sec + 43, "           ", 11);
        while (label[n] && n < 11) {
            sec[43 + n] = (uint8_t)label[n];
            n++;
        }
    }
    kmemcpy(sec + 54, fat12 ? "FAT12   " : (total > 65535U ? "FAT16   " : "FAT16   "), 8);
    sec[510] = 0x55;
    sec[511] = 0xAA;
    if (blk_write(dev, 0, 1, sec) != 0)
        return -1;
    kmemset(sec, 0, 512);
    if (fat12) {
        sec[0] = 0xF8; sec[1] = 0xFF; sec[2] = 0xFF;
    } else {
        sec[0] = 0xF8; sec[1] = 0xFF; sec[2] = 0xFF; sec[3] = 0xFF;
    }
    if (blk_write(dev, rsvd, 1, sec) != 0)
        return -1;
    if (blk_write(dev, rsvd + fat_secs, 1, sec) != 0)
        return -1;
    (void)root_secs;
    return 0;
}

static int fat_label(vfs_mount_t *mnt, char *out, uint32_t cap)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    uint32_t i, n = 0;
    uint32_t at = f->is_fat32 ? 71U : 43U;
    if (!out || cap == 0)
        return -1;
    if (blk_read(f->dev, f->part_lba, 1, g_fat_sec) == 0 && g_fat_sec[at - 5U] == 0x29) {
        for (i = 0; i < 11 && n + 1 < cap; i++) {
            char c = (char)g_fat_sec[at + i];
            if (c == '\0')
                break;
            if (c == ' ' && n == 0)
                continue;
            out[n++] = c;
        }
        while (n > 0 && out[n - 1] == ' ')
            n--;
    }
    if (n == 0 && f->dev)
        kstrncpy(out, f->dev->name, cap - 1);
    else
        out[n] = '\0';
    out[cap - 1] = '\0';
    return 0;
}

static int fat_set_label(vfs_mount_t *mnt, const char *label)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    uint8_t name[11];
    uint32_t at = f->is_fat32 ? 71U : 43U;
    uint32_t i, s, n = (uint32_t)kstrlen(label);
    uint32_t root = f->is_fat32 ? clus_to_lba(f, f->root_clus) : f->root_lba;
    uint32_t secs = f->is_fat32 ? f->sec_per_clus : f->root_secs;

    if (n > 11 || blk_read(f->dev, f->part_lba, 1, g_fat_sec) != 0 ||
        g_fat_sec[at - 5U] != 0x29)
        return -1;
    kmemset(name, ' ', sizeof(name));
    kmemcpy(name, label, n);
    kmemcpy(g_fat_sec + at, name, sizeof(name));
    if (blk_write(f->dev, f->part_lba, 1, g_fat_sec) != 0)
        return -1;
    /* Other systems read the name from the root directory entry. */
    for (s = 0; s < secs; s++) {
        if (blk_read(f->dev, root + s, 1, g_dir_sec) != 0)
            return -1;
        for (i = 0; i < 512; i += 32) {
            uint8_t *e = g_dir_sec + i;
            if (e[0] == 0)
                return 0;
            if (e[0] != 0xE5 && e[11] != 0x0F && (e[11] & 0x08)) {
                kmemcpy(e, name, sizeof(name));
                return blk_write(f->dev, root + s, 1, g_dir_sec) == 0 ? 0 : -1;
            }
        }
    }
    return 0;
}

static int fat_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_entry_t e;
    if (fat_resolve(f, rel, &e) != 0)
        return -1;

    uint16_t mode = (e.attr & 0x10) ? (S_IFDIR | 0755U) : (S_IFREG | 0755U);
    st->ino = icache_put_at(f, e.first_clus, e.size, mode, e.lba, (uint16_t)e.idx);
    if (st->ino == 0)
        return -1;
    st->mode = mode;
    st->links = 1;
    st->size = e.size;
    st->mtime = e.mtime;
    {
        fat_icache_t *ic = icache_get(st->ino);
        if (ic && ic->mtime && (ic->mtime & ~1U) == e.mtime)
            st->mtime = ic->mtime;
    }
    return 0;
}

static int fat_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_entry_t dir;
    if (fat_resolve(f, rel, &dir) != 0 || !(dir.attr & 0x10))
        return -1;

    char name[VFS_MAX_NAME];
    fat_entry_t ent;
    if (fat_scan_dir(f, dir.first_clus, NULL, index, name, &ent) != 0)
        return -1;

    uint16_t mode = (ent.attr & 0x10) ? (S_IFDIR | 0755U) : (S_IFREG | 0755U);
    out->ino = icache_put_at(f, ent.first_clus, ent.size, mode, ent.lba, (uint16_t)ent.idx);
    if (out->ino == 0)
        return -1;
    out->mode = mode;
    out->size = ent.size;
    out->mtime = ent.mtime;
    kstrncpy(out->name, name, VFS_MAX_NAME - 1);
    out->name[VFS_MAX_NAME - 1] = '\0';
    return 0;
}

static int fat_readdir_batch(vfs_mount_t *mnt, const char *rel,
                             uint32_t start_index, vfs_dirent_t *out,
                             uint32_t max_entries)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_entry_t dir;
    if (!out || max_entries == 0)
        return 0;
    if (fat_resolve(f, rel, &dir) != 0 || !(dir.attr & 0x10))
        return -1;

    uint32_t seen = 0;
    uint32_t got = 0;
    uint32_t slot = 0;
    uint32_t last_lba = 0xFFFFFFFFU;
    char lfn[VFS_MAX_NAME];
    uint8_t lfn_sum = 0;
    int lfn_expect = 0;
    int lfn_ok = 0;
    kmemset(lfn, 0, sizeof(lfn));

    while (got < max_entries) {
        uint32_t lba;
        int idx;
        const uint8_t *e;
        if (fat_dir_lba(f, dir.first_clus, slot, &lba, &idx) != 0)
            break;
        if (lba != last_lba) {
            if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
                break;
            last_lba = lba;
        }
        e = g_dir_sec + idx * 32;
        slot++;

        if (e[0] == 0x00)
            break;
        if (e[0] == 0xE5) {
            lfn_ok = 0;
            lfn_expect = 0;
            continue;
        }
        if (e[11] == 0x0F) {
            int seq = e[0] & 0x1F;
            if (seq < 1 || seq > 20) {
                lfn_ok = 0;
                lfn_expect = 0;
                continue;
            }
            if (e[0] & 0x40) {
                kmemset(lfn, 0, sizeof(lfn));
                lfn_sum = e[13];
                lfn_expect = seq;
                lfn_ok = 1;
            }
            if (!lfn_ok || seq != lfn_expect || e[13] != lfn_sum) {
                lfn_ok = 0;
                lfn_expect = 0;
                continue;
            }
            fat_lfn_put(lfn, seq, e);
            lfn_expect = seq - 1;
            continue;
        }
        if (e[11] & 0x08) {
            lfn_ok = 0;
            lfn_expect = 0;
            continue;
        }

        char name[VFS_MAX_NAME];
        if (lfn_ok && lfn_expect == 0 && lfn[0] && fat_lfn_checksum(e) == lfn_sum)
            kstrncpy(name, lfn, VFS_MAX_NAME - 1);
        else
            format_83_name(e, name);
        name[VFS_MAX_NAME - 1] = '\0';
        lfn_ok = 0;
        lfn_expect = 0;
        if (name[0] == '\0')
            continue;

        if (seen >= start_index) {
            fat_entry_t ent;
            entry_loc(f, e, lba, idx, &ent);
            uint16_t mode = (ent.attr & 0x10) ? (S_IFDIR | 0755U) : (S_IFREG | 0755U);
            uint32_t ino = icache_put_at(f, ent.first_clus, ent.size, mode,
                                         ent.lba, (uint16_t)ent.idx);
            if (ino == 0)
                break;
            out[got].ino = ino;
            out[got].mode = mode;
            out[got].size = ent.size;
            out[got].mtime = ent.mtime;
            kstrncpy(out[got].name, name, VFS_MAX_NAME - 1);
            out[got].name[VFS_MAX_NAME - 1] = '\0';
            got++;
        }
        seen++;
    }
    return (int)got;
}

static int fat_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_icache_t *ic = icache_get(ino);
    if (!ic)
        return -1;

    if (offset >= ic->size)
        return 0;
    if (offset + len > ic->size)
        len = ic->size - offset;

    uint32_t clus_bytes = (uint32_t)f->sec_per_clus * 512U;
    uint32_t skip_clus = offset / clus_bytes;
    uint32_t clus_off  = offset % clus_bytes;
    uint32_t clus = fat_file_clus(f, ic, skip_clus);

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
    fat_cache_invalidate();
    for (uint8_t n = 0; n < f->num_fats; n++) {
        uint32_t fat_lba = f->fat_lba + n * f->fat_secs;
        if (f->is_fat12) {
            uint32_t off = clus + (clus / 2U);
            uint32_t sec = fat_lba + (off >> 9);
            uint32_t boff = off & 511U;
            uint8_t b0, b1;
            uint16_t cur, nv;
            if (blk_read(f->dev, sec, 1, g_fat_sec) != 0)
                return -1;
            b0 = g_fat_sec[boff];
            if (boff == 511U) {
                uint8_t sec1[512];
                if (blk_read(f->dev, sec + 1U, 1, sec1) != 0)
                    return -1;
                b1 = sec1[0];
                cur = (uint16_t)b0 | ((uint16_t)b1 << 8);
                if (clus & 1U)
                    nv = (uint16_t)((cur & 0x000F) | ((val & 0x0FFF) << 4));
                else
                    nv = (uint16_t)((cur & 0xF000) | (val & 0x0FFF));
                g_fat_sec[boff] = (uint8_t)nv;
                sec1[0] = (uint8_t)(nv >> 8);
                if (blk_write(f->dev, sec, 1, g_fat_sec) != 0)
                    return -1;
                if (blk_write(f->dev, sec + 1U, 1, sec1) != 0)
                    return -1;
            } else {
                b1 = g_fat_sec[boff + 1U];
                cur = (uint16_t)b0 | ((uint16_t)b1 << 8);
                if (clus & 1U)
                    nv = (uint16_t)((cur & 0x000F) | ((val & 0x0FFF) << 4));
                else
                    nv = (uint16_t)((cur & 0xF000) | (val & 0x0FFF));
                g_fat_sec[boff] = (uint8_t)nv;
                g_fat_sec[boff + 1U] = (uint8_t)(nv >> 8);
                if (blk_write(f->dev, sec, 1, g_fat_sec) != 0)
                    return -1;
            }
        } else if (f->is_fat32) {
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

static void fat_fsinfo_update(fat_state_t *f, int32_t delta)
{
    if (f->free_clus == 0xFFFFFFFFU || delta == 0)
        return;
    if (delta < 0) {
        uint32_t sub = (uint32_t)(-delta);
        f->free_clus = (f->free_clus > sub) ? (f->free_clus - sub) : 0U;
    } else {
        f->free_clus += (uint32_t)delta;
        if (f->free_clus > f->total_clus)
            f->free_clus = f->total_clus;
    }
    if (f->is_fat32 && f->fsinfo_lba) {
        if (blk_read(f->dev, f->fsinfo_lba, 1, g_dir_sec) == 0 &&
            le32(g_dir_sec + 0) == 0x41615252U &&
            le32(g_dir_sec + 484) == 0x61417272U &&
            le32(g_dir_sec + 508) == 0xAA550000U) {
            put_le32(g_dir_sec + 488, f->free_clus);
            blk_write(f->dev, f->fsinfo_lba, 1, g_dir_sec);
        }
    }
}

static uint32_t fat_alloc_clus(fat_state_t *f)
{
    uint32_t eoc = f->is_fat32 ? 0x0FFFFFFFU : (f->is_fat12 ? 0x0FFFU : 0xFFFFU);
    for (uint32_t c = 2; c < f->total_clus + 2U; c++) {
        /* free clusters read as 0 */
        uint32_t raw;
        if (f->is_fat12) {
            raw = fat12_get(f, c);
        } else if (f->is_fat32) {
            uint32_t off = c * 4U;
            if (fat_cache_read(f->dev, f->fat_lba + (off >> 9)) != 0)
                return 0;
            raw = le32(g_fat_cache + (off & 511U)) & 0x0FFFFFFFU;
        } else {
            uint32_t off = c * 2U;
            if (fat_cache_read(f->dev, f->fat_lba + (off >> 9)) != 0)
                return 0;
            raw = le16(g_fat_cache + (off & 511U));
        }
        if (raw == 0) {
            if (fat_set_entry(f, c, eoc) != 0)
                return 0;
            uint32_t lba = clus_to_lba(f, c);
            kmemset(g_dir_sec, 0, 512);
            for (uint8_t s = 0; s < f->sec_per_clus; s++)
                blk_write(f->dev, lba + s, 1, g_dir_sec);
            fat_fsinfo_update(f, -1);
            return c;
        }
    }
    return 0;
}

static void fat_free_chain(fat_state_t *f, uint32_t clus)
{
    int32_t freed = 0;
    while (clus >= 2 && clus < 0x0FFFFFF8U) {
        uint32_t nxt = fat_next_clus(f, clus);
        fat_set_entry(f, clus, 0);
        freed++;
        clus = nxt;
    }
    if (freed > 0)
        fat_fsinfo_update(f, freed);
}

static int fat_sfn_valid_char(char c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return 1;
    switch (c) {
    case '$': case '%': case '\'': case '-': case '_': case '@':
    case '~': case '`': case '!': case '(': case ')': case '{':
    case '}': case '^': case '#': case '&':
        return 1;
    default:
        return 0;
    }
}

static int name_to_83(const char *name, uint8_t out[11])
{
    const char *start = name;
    const char *last_dot = NULL;
    const char *p;
    int o = 0;

    kmemset(out, ' ', 11);
    if (!name || !name[0])
        return -1;
    if ((name[0] == '.' && name[1] == '\0') ||
        (name[0] == '.' && name[1] == '.' && name[2] == '\0'))
        return -1;

    /* Skip leading dots and spaces so dotfiles (.bashrc, .crisp_user, .config)
     * get a valid VFAT 8.3 short alias alongside their LFN entry. */
    while (*start == '.' || *start == ' ')
        start++;
    if (!*start) {
        out[0] = '_';
        return 0;
    }

    for (p = start; *p; p++) {
        if (*p == '.')
            last_dot = p;
    }

    for (p = start; *p && p != last_dot && o < 8; p++) {
        char c = *p;
        if (c == '.' || c == ' ')
            continue;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (!fat_sfn_valid_char(c))
            c = '_';
        out[o++] = (uint8_t)c;
    }
    if (o == 0)
        out[0] = '_';

    if (last_dot && last_dot[1]) {
        o = 8;
        for (p = last_dot + 1; *p && o < 11; p++) {
            char c = *p;
            if (c == '.' || c == ' ')
                continue;
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 'a' + 'A');
            if (!fat_sfn_valid_char(c))
                c = '_';
            out[o++] = (uint8_t)c;
        }
    }
    return 0;
}

typedef struct {
    uint32_t lba;
    int      idx;
} fat_slot_t;

static int fat_short_taken(fat_state_t *f, uint32_t dir_clus, const uint8_t sfn[11])
{
    uint32_t slot = 0;
    for (;;) {
        uint32_t lba;
        int idx;
        const uint8_t *e;
        if (fat_dir_lba(f, dir_clus, slot, &lba, &idx) != 0)
            return 0;
        if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
            return 0;
        e = g_dir_sec + idx * 32;
        slot++;
        if (e[0] == 0x00)
            return 0;
        if (e[0] == 0xE5 || e[11] == 0x0F)
            continue;
        if (kmemcmp(e, sfn, 11) == 0)
            return 1;
    }
}

static int fat_make_short(fat_state_t *f, uint32_t dir_clus, const char *name, uint8_t out[11])
{
    uint8_t base[11];
    if (name_to_83(name, base) != 0)
        return -1;
    /* Dotfiles always get a ~N alias so e.g. '.bashrc' never collides with 'bashrc'. */
    if (name[0] != '.' && !fat_short_taken(f, dir_clus, base)) {
        kmemcpy(out, base, 11);
        return 0;
    }
    for (int n = 1; n < 100; n++) {
        char tmp[16];
        int t = 0;
        uint8_t cand[11];
        kmemset(cand, ' ', 11);
        for (int i = 0; i < 8 && base[i] != ' '; i++)
            tmp[t++] = (char)base[i];
        tmp[t] = '\0';
        {
            char gen[20];
            int glen;
            kstrcpy(gen, tmp);
            glen = (int)kstrlen(gen);
            if (n >= 10 && glen > 6)
                glen = 6;
            else if (glen > 7)
                glen = 7;
            gen[glen++] = '~';
            if (n >= 10) {
                gen[glen++] = (char)('0' + n / 10);
                gen[glen++] = (char)('0' + n % 10);
            } else {
                gen[glen++] = (char)('0' + n);
            }
            gen[glen] = '\0';
            name_to_83(gen, cand);
            for (int i = 0; i < 3; i++)
                cand[8 + i] = base[8 + i];
        }
        if (!fat_short_taken(f, dir_clus, cand)) {
            kmemcpy(out, cand, 11);
            return 0;
        }
    }
    return -1;
}

static int fat_find_named(fat_state_t *f, uint32_t dir_clus, const char *name,
                          fat_slot_t *lfn_slots, int *lfn_n, fat_slot_t *short_slot,
                          fat_entry_t *out_ent)
{
    uint32_t slot = 0;
    char lfn[VFS_MAX_NAME];
    uint8_t lfn_sum = 0;
    int lfn_ok = 0;
    int nlf = 0;
    fat_slot_t pending[20];

    kmemset(lfn, 0, sizeof(lfn));
    if (lfn_n)
        *lfn_n = 0;

    for (;;) {
        uint32_t lba;
        int idx;
        const uint8_t *e;
        fat_slot_t here;
        if (fat_dir_lba(f, dir_clus, slot, &lba, &idx) != 0)
            return -1;
        if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
            return -1;
        e = g_dir_sec + idx * 32;
        here.lba = lba;
        here.idx = idx;
        slot++;
        if (e[0] == 0x00)
            return -1;
        if (e[0] == 0xE5) {
            lfn_ok = 0;
            nlf = 0;
            continue;
        }
        if (e[11] == 0x0F) {
            int seq = e[0] & 0x1F;
            if ((e[0] & 0x40) || !lfn_ok) {
                kmemset(lfn, 0, sizeof(lfn));
                lfn_sum = e[13];
                lfn_ok = 1;
                nlf = 0;
            }
            if (nlf < 20)
                pending[nlf++] = here;
            if (seq >= 1 && seq <= 20)
                fat_lfn_put(lfn, seq, e);
            continue;
        }
        if (e[11] & 0x08) {
            lfn_ok = 0;
            nlf = 0;
            continue;
        }
        {
            char vis[VFS_MAX_NAME];
            char shortn[16];
            if (lfn_ok && lfn[0] && fat_lfn_checksum(e) == lfn_sum)
                kstrncpy(vis, lfn, VFS_MAX_NAME - 1);
            else
                format_83_name(e, vis);
            vis[VFS_MAX_NAME - 1] = '\0';
            format_83_name(e, shortn);
            if (str_ieq(vis, name) || str_ieq(shortn, name)) {
                if (short_slot)
                    *short_slot = here;
                if (lfn_slots && lfn_n && lfn_ok && fat_lfn_checksum(e) == lfn_sum) {
                    for (int i = 0; i < nlf; i++)
                        lfn_slots[i] = pending[i];
                    *lfn_n = nlf;
                }
                if (out_ent)
                    entry_loc(f, e, lba, idx, out_ent);
                return 0;
            }
        }
        lfn_ok = 0;
        nlf = 0;
    }
}

static int fat_find_free_run(fat_state_t *f, uint32_t dir_clus, int need, fat_slot_t *slots)
{
    uint32_t slot = 0;
    int run = 0;
    fat_slot_t pending[21];
    if (need < 1 || need > 21)
        return -1;
    for (;;) {
        uint32_t lba;
        int idx;
        const uint8_t *e;
        if (fat_dir_lba(f, dir_clus, slot, &lba, &idx) != 0) {
            if (fat_dir_grow(f, dir_clus) != 0)
                return -1;
            continue;
        }
        if (blk_read(f->dev, lba, 1, g_dir_sec) != 0)
            return -1;
        e = g_dir_sec + idx * 32;
        if (e[0] == 0x00 || e[0] == 0xE5) {
            pending[run].lba = lba;
            pending[run].idx = idx;
            run++;
            if (run >= need) {
                for (int i = 0; i < need; i++)
                    slots[i] = pending[i];
                return 0;
            }
        } else {
            run = 0;
        }
        slot++;
        if (slot > 65535U)
            return -1;
    }
}

static void fat_lfn_store_char(uint8_t *e, int i, char c)
{
    static const uint8_t off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    e[off[i]] = (uint8_t)c;
    e[off[i] + 1] = 0;
}

static int fat_write_lfn_name(fat_state_t *f, const fat_slot_t *slots, int nlf,
                              const char *name, const uint8_t sfn[11],
                              uint8_t attr, uint32_t clus)
{
    int nlen = (int)kstrlen(name);
    uint8_t sum = fat_lfn_checksum(sfn);
    int total = nlf + 1;
    for (int s = 0; s < total; s++) {
        if (blk_read(f->dev, slots[s].lba, 1, g_dir_sec) != 0)
            return -1;
        uint8_t *e = g_dir_sec + slots[s].idx * 32;
        kmemset(e, 0, 32);
        if (s < nlf) {
            int seq = nlf - s;
            int base = (seq - 1) * 13;
            e[0] = (uint8_t)seq;
            if (s == 0)
                e[0] |= 0x40;
            e[11] = 0x0F;
            e[13] = sum;
            for (int i = 0; i < 13; i++) {
                int pos = base + i;
                if (pos < nlen)
                    fat_lfn_store_char(e, i, name[pos]);
                else if (pos == nlen)
                    fat_lfn_store_char(e, i, 0);
                else {
                    static const uint8_t off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                    e[off[i]] = 0xFF;
                    e[off[i] + 1] = 0xFF;
                }
            }
        } else {
            uint16_t ddate, dtime;
            unix_to_dos_dt(rtc_unix_time(), &ddate, &dtime);
            kmemcpy(e, sfn, 11);
            e[11] = attr;
            put_le16(e + 14, dtime);
            put_le16(e + 16, ddate);
            put_le16(e + 18, ddate);
            if (f->is_fat32)
                put_le16(e + 20, (uint16_t)(clus >> 16));
            put_le16(e + 22, dtime);
            put_le16(e + 24, ddate);
            put_le16(e + 26, (uint16_t)clus);
            put_le32(e + 28, 0);
        }
        if (blk_write(f->dev, slots[s].lba, 1, g_dir_sec) != 0)
            return -1;
    }
    return 0;
}

static int fat_delete_slots(fat_state_t *f, const fat_slot_t *slots, int n)
{
    for (int i = 0; i < n; i++) {
        if (blk_read(f->dev, slots[i].lba, 1, g_dir_sec) != 0)
            return -1;
        g_dir_sec[slots[i].idx * 32] = 0xE5;
        if (blk_write(f->dev, slots[i].lba, 1, g_dir_sec) != 0)
            return -1;
    }
    return 0;
}

static int fat_update_entry(fat_state_t *f, fat_icache_t *ic)
{
    uint8_t *e;
    uint32_t now;
    uint16_t ddate, dtime;

    if (!ic->entry_lba)
        return 0;
    if (blk_read(f->dev, ic->entry_lba, 1, g_dir_sec) != 0)
        return -1;
    e = g_dir_sec + ic->entry_idx * 32;
    now = rtc_unix_time();
    unix_to_dos_dt(now, &ddate, &dtime);
    ic->mtime = now;
    put_le16(e + 18, ddate);
    put_le16(e + 22, dtime);
    put_le16(e + 24, ddate);
    put_le16(e + 26, (uint16_t)ic->first_clus);
    if (f->is_fat32)
        put_le16(e + 20, (uint16_t)(ic->first_clus >> 16));
    put_le32(e + 28, ic->size);
    return blk_write(f->dev, ic->entry_lba, 1, g_dir_sec) != 0 ? -1 : 0;
}

static fat_icache_t *icache_at(fat_state_t *vol, const fat_slot_t *slot)
{
    for (uint32_t i = 0; i < FAT_ICACHE_SIZE; i++) {
        if (g_icache[i].used && g_icache[i].vol == vol &&
            g_icache[i].entry_lba == slot->lba &&
            g_icache[i].entry_idx == slot->idx)
            return &g_icache[i];
    }
    return NULL;
}

static int fat_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_icache_t *ic = icache_get(ino);
    if (!ic)
        return -1;

    uint32_t clus_bytes = (uint32_t)f->sec_per_clus * 512U;
    if (ic->first_clus < 2) {
        uint32_t nc = fat_alloc_clus(f);
        if (!nc)
            return -1;
        ic->first_clus = nc;
        icache_drop_clmt(ic);
        if (fat_update_entry(f, ic) != 0)
            return -1;
    }

    const uint8_t *src = (const uint8_t *)buf;
    uint32_t done = 0;
    while (done < len) {
        uint32_t pos = offset + done;
        uint32_t skip = pos / clus_bytes;
        uint32_t clus_off = pos % clus_bytes;
        uint32_t clus;
        uint32_t prev = 0;
        if (ic->clmt && skip > 0 && pos < ic->size) {
            clus = fat_file_clus(f, ic, skip);
            skip = 0;
        } else {
            clus = ic->first_clus;
        }
        while (skip--) {
            uint32_t nxt = fat_next_clus(f, clus);
            if (nxt >= 0x0FFFFFF8U) {
                nxt = fat_alloc_clus(f);
                if (!nxt)
                    return done ? (int)done : -1;
                fat_set_entry(f, clus, nxt);
                icache_drop_clmt(ic);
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
    if (fat_update_entry(f, ic) != 0)
        return -1;
    if (ic->refs && ic->size >= FAT_FASTSEEK_MIN && !ic->clmt)
        (void)fat_build_clmt(f, ic);
    return (int)done;
}

static int fat_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    fat_icache_t *ic = icache_get(ino);
    if (!ic)
        return -1;
    if (new_size == 0 && ic->first_clus >= 2) {
        fat_free_chain(f, ic->first_clus);
        ic->first_clus = 0;
    }
    ic->size = new_size;
    if (fat_update_entry(f, ic) != 0)
        return -1;
    icache_drop_clmt(ic);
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
        kstrncpy(leaf, copy, VFS_MAX_NAME - 1);
        leaf[VFS_MAX_NAME - 1] = '\0';
        return leaf[0] ? 0 : -1;
    }
    kstrncpy(leaf, slash + 1, VFS_MAX_NAME - 1);
    leaf[VFS_MAX_NAME - 1] = '\0';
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
    char leaf[VFS_MAX_NAME];
    uint8_t sfn[11];
    fat_slot_t slots[21];
    int nlen;
    int nlf;
    uint32_t clus = 0;
    uint8_t attr;
    if (fat_split_parent(f, rel, &dir_clus, leaf) != 0)
        return -1;
    if (fat_find_named(f, dir_clus, leaf, NULL, NULL, NULL, NULL) == 0)
        return -1;
    if (fat_make_short(f, dir_clus, leaf, sfn) != 0)
        return -1;
    nlen = (int)kstrlen(leaf);
    nlf = (nlen + 12) / 13;
    if (nlf < 1)
        nlf = 1;
    if (fat_find_free_run(f, dir_clus, nlf + 1, slots) != 0)
        return -1;
    if (mode & S_IFDIR) {
        clus = fat_alloc_clus(f);
        if (!clus)
            return -1;
        attr = 0x10;
    } else {
        attr = 0x20;
    }
    if (fat_write_lfn_name(f, slots, nlf, leaf, sfn, attr, clus) != 0)
        return -1;
    if (out_ino) {
        *out_ino = icache_put_at(f, clus, 0, attr == 0x10 ? (S_IFDIR | 0755U) : (S_IFREG | 0755U),
                                 attr == 0x10 ? 0U : slots[nlf].lba, (uint16_t)slots[nlf].idx);
        if (*out_ino == 0)
            return -1;
    }
    return 0;
}

static int fat_unlink_name(fat_state_t *f, uint32_t dir_clus, const char *leaf, int free_data)
{
    fat_slot_t lfn_slots[20];
    fat_slot_t short_slot;
    fat_entry_t ent;
    int nlf = 0;
    if (fat_find_named(f, dir_clus, leaf, lfn_slots, &nlf, &short_slot, &ent) != 0)
        return -1;
    if (fat_delete_slots(f, lfn_slots, nlf) != 0)
        return -1;
    if (fat_delete_slots(f, &short_slot, 1) != 0)
        return -1;
    if (free_data) {
        fat_icache_t *ic = icache_at(f, &short_slot);
        if (ic) {
            ic->entry_lba = 0;
            if (!ic->refs) {
                icache_drop_clmt(ic);
                ic->used = false;
            }
        }
    }
    if (free_data && ent.first_clus >= 2)
        fat_free_chain(f, ent.first_clus);
    return 0;
}

static int fat_unlink(vfs_mount_t *mnt, const char *rel)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    uint32_t dir_clus = 0;
    char leaf[VFS_MAX_NAME];
    if (fat_split_parent(f, rel, &dir_clus, leaf) != 0)
        return -1;
    return fat_unlink_name(f, dir_clus, leaf, 1);
}

static int fat_rename(vfs_mount_t *mnt, const char *old_rel, const char *new_rel)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    uint32_t old_dir = 0, new_dir = 0;
    char old_leaf[VFS_MAX_NAME], new_leaf[VFS_MAX_NAME];
    fat_entry_t ent;
    uint8_t sfn[11];
    fat_slot_t slots[21];
    int nlen, nlf;
    if (fat_split_parent(f, old_rel, &old_dir, old_leaf) != 0)
        return -1;
    if (fat_split_parent(f, new_rel, &new_dir, new_leaf) != 0)
        return -1;
    fat_slot_t old_slot;
    fat_icache_t *moved;
    if (fat_find_named(f, old_dir, old_leaf, NULL, NULL, &old_slot, &ent) != 0)
        return -1;
    if (fat_find_named(f, new_dir, new_leaf, NULL, NULL, NULL, NULL) == 0) {
        if (fat_unlink_name(f, new_dir, new_leaf, 1) != 0)
            return -1;
    }
    if (fat_make_short(f, new_dir, new_leaf, sfn) != 0)
        return -1;
    nlen = (int)kstrlen(new_leaf);
    nlf = (nlen + 12) / 13;
    if (nlf < 1)
        nlf = 1;
    if (fat_find_free_run(f, new_dir, nlf + 1, slots) != 0)
        return -1;
    if (fat_write_lfn_name(f, slots, nlf, new_leaf, sfn, ent.attr, ent.first_clus) != 0)
        return -1;
    /* Restore original size on the new short entry. */
    if (blk_read(f->dev, slots[nlf].lba, 1, g_dir_sec) != 0)
        return -1;
    put_le32(g_dir_sec + slots[nlf].idx * 32 + 28, ent.size);
    if (blk_write(f->dev, slots[nlf].lba, 1, g_dir_sec) != 0)
        return -1;
    moved = icache_at(f, &old_slot);
    if (moved) {
        moved->entry_lba = slots[nlf].lba;
        moved->entry_idx = (uint16_t)slots[nlf].idx;
    }
    return fat_unlink_name(f, old_dir, old_leaf, 0);
}

static int fat_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->fs_name, f->is_fat32 ? "fat32" : (f->is_fat12 ? "fat12" : "fat16"));
    out->total_blocks = f->total_secs;
    if (f->free_clus == 0xFFFFFFFFU) {
        uint32_t fc = 0U;
        for (uint32_t c = 2U; c < f->total_clus + 2U; c++) {
            uint32_t raw;
            if (f->is_fat12) {
                raw = fat12_get(f, c);
            } else if (f->is_fat32) {
                uint32_t off = c * 4U;
                if (fat_cache_read(f->dev, f->fat_lba + (off >> 9)) != 0)
                    break;
                raw = le32(g_fat_cache + (off & 511U)) & 0x0FFFFFFFU;
            } else {
                uint32_t off = c * 2U;
                if (fat_cache_read(f->dev, f->fat_lba + (off >> 9)) != 0)
                    break;
                raw = le16(g_fat_cache + (off & 511U));
            }
            if (raw == 0U)
                fc++;
        }
        f->free_clus = fc;
    }
    out->free_blocks = f->free_clus * (uint32_t)f->sec_per_clus;
    out->block_size = 512;
    return 0;
}

static int fat_sync(vfs_mount_t *mnt)
{
    fat_state_t *f = (fat_state_t *)mnt->fs_data;

    if (f && f->dev && f->dev->scsi_id == 0xFF)
        return floppy_sync();
    return 0;
}

static int fat_chmod(vfs_mount_t *mnt, const char *rel, uint16_t mode)
{
    vfs_stat_t st;
    (void)mode;
    if (!mnt || !rel)
        return -1;
    if (rel[0] == '\0')
        return 0;
    return fat_stat(mnt, rel, &st) == 0 ? 0 : -1;
}

static int op_fat_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    int r;
    preempt_disable();
    r = fat_mount(mnt, dev);
    preempt_enable();
    return r;
}

static int op_fat_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st)
{
    int r;
    preempt_disable();
    r = fat_stat(mnt, rel, st);
    preempt_enable();
    return r;
}

static int op_fat_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    int r;
    preempt_disable();
    r = fat_readdir(mnt, rel, index, out);
    preempt_enable();
    return r;
}

static int op_fat_readdir_batch(vfs_mount_t *mnt, const char *rel,
                                uint32_t start_index, vfs_dirent_t *out,
                                uint32_t max_entries)
{
    int r;
    preempt_disable();
    r = fat_readdir_batch(mnt, rel, start_index, out, max_entries);
    preempt_enable();
    return r;
}

static int op_fat_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    int r;
    preempt_disable();
    r = fat_read(mnt, ino, offset, buf, len);
    preempt_enable();
    return r;
}

static int op_fat_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    int r;
    preempt_disable();
    r = fat_write(mnt, ino, offset, buf, len);
    preempt_enable();
    return r;
}

static int op_fat_create(vfs_mount_t *mnt, const char *rel, uint16_t mode, uint32_t *out_ino)
{
    int r;
    preempt_disable();
    r = fat_create(mnt, rel, mode, out_ino);
    preempt_enable();
    return r;
}

static int op_fat_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    int r;
    preempt_disable();
    r = fat_truncate(mnt, ino, new_size);
    preempt_enable();
    return r;
}

static int op_fat_unlink(vfs_mount_t *mnt, const char *rel)
{
    int r;
    preempt_disable();
    r = fat_unlink(mnt, rel);
    preempt_enable();
    return r;
}

static int op_fat_rename(vfs_mount_t *mnt, const char *old_rel, const char *new_rel)
{
    int r;
    preempt_disable();
    r = fat_rename(mnt, old_rel, new_rel);
    preempt_enable();
    return r;
}

static int op_fat_chmod(vfs_mount_t *mnt, const char *rel, uint16_t mode)
{
    int r;
    preempt_disable();
    r = fat_chmod(mnt, rel, mode);
    preempt_enable();
    return r;
}

static int op_fat_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    int r;
    preempt_disable();
    r = fat_statfs(mnt, out);
    preempt_enable();
    return r;
}

static int op_fat_sync(vfs_mount_t *mnt)
{
    int r;
    preempt_disable();
    r = fat_sync(mnt);
    preempt_enable();
    return r;
}

static int op_fat_retain(vfs_mount_t *mnt, uint32_t ino)
{
    int r;
    preempt_disable();
    r = fat_retain(mnt, ino);
    preempt_enable();
    return r;
}

static void op_fat_release(vfs_mount_t *mnt, uint32_t ino)
{
    preempt_disable();
    fat_release(mnt, ino);
    preempt_enable();
}

static int op_fat_format(blk_dev_t *dev, const char *label)
{
    int r;
    preempt_disable();
    r = fat_format(dev, label);
    preempt_enable();
    return r;
}

static int op_fat_label(vfs_mount_t *mnt, char *out, uint32_t cap)
{
    int r;
    preempt_disable();
    r = fat_label(mnt, out, cap);
    preempt_enable();
    return r;
}

static int op_fat_set_label(vfs_mount_t *mnt, const char *label)
{
    int r;
    preempt_disable();
    r = fat_set_label(mnt, label);
    preempt_enable();
    return r;
}

const fs_ops_t fat_ops = {
    .name     = "fat",
    .mount    = op_fat_mount,
    .umount   = NULL,
    .stat     = op_fat_stat,
    .readdir  = op_fat_readdir,
    .readdir_batch = op_fat_readdir_batch,
    .read     = op_fat_read,
    .write    = op_fat_write,
    .create   = op_fat_create,
    .truncate = op_fat_truncate,
    .unlink   = op_fat_unlink,
    .rename   = op_fat_rename,
    .rmdir    = op_fat_unlink,
    .chmod    = op_fat_chmod,
    .symlink  = NULL,
    .readlink = NULL,
    .statfs   = op_fat_statfs,
    .sync     = op_fat_sync,
    .retain   = op_fat_retain,
    .release  = op_fat_release,
    .format   = op_fat_format,
    .label    = op_fat_label,
    .set_label = op_fat_set_label,
};
