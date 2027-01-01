/*
 * the crisp filesystem (crispfs) — native tiny Unix filesystem for the crisp OS
 *
 * On-disk layout (big-endian 68k native, 512-byte blocks):
 *   Block 0:                  Superblock (magic "CRSPFS02")
 *   inode_bitmap_blk .. :     Inode allocation bitmap (1 bit per inode)
 *   block_bitmap_blk .. :     Data block allocation bitmap (1 bit per block)
 *   inode_table_blk  .. :     Inode array (64 bytes/inode, 8 inodes/block)
 *   data_start_blk   .. :     Data blocks (files & directories)
 *
 * Inode 1 is the root directory '/'.
 * Each inode supports 10 direct blocks + 1 single-indirect + 1 double-indirect
 * + 1 triple-indirect. The triple-indirect pointer occupies the former unused
 * uid/gid inode bytes, so existing CRSPFS02 volumes remain readable.
 * Directory entries are variable-length records that never span a 512-byte block.
 */
#include "crisp.h"
#include "vfs.h"
#include "proc.h"
#include "kalloc.h"
#include "kstring.h"

#define CRISPFS_MAGIC       "CRSPFS02"
#define CRISPFS_DIRECT      10
#define CRISPFS_INODES_BLK  8   /* 512 / 64 */
#define CRISPFS_PTRS_BLK    128 /* 512 / 4 */
#define CRISPFS_DIRENT_HDR  6
#define CRISPFS_DIRENT_MIN  8
#define CRISPFS_DINDIR_LB   (CRISPFS_PTRS_BLK * CRISPFS_PTRS_BLK)
#define CRISPFS_TINDIR_LB   (CRISPFS_DINDIR_LB * CRISPFS_PTRS_BLK)
#define CRISPFS_MAX_LBLK    (CRISPFS_DIRECT + CRISPFS_PTRS_BLK + CRISPFS_DINDIR_LB + CRISPFS_TINDIR_LB)

typedef struct {
    char     magic[8];          /* "CRSPFS02" */
    uint32_t total_blocks;
    uint32_t inode_count;
    uint32_t inode_bitmap_blk;
    uint32_t block_bitmap_blk;
    uint32_t inode_table_blk;
    uint32_t data_start_blk;
    uint32_t free_blocks;
    uint32_t free_inodes;
    char     label[32];
} crisp_sb_t;

typedef struct {
    uint16_t mode;
    uint16_t links;
    uint32_t tindirect;
    uint32_t size;
    uint32_t mtime;
    uint32_t direct[CRISPFS_DIRECT];
    uint32_t indirect;
    uint32_t dindirect;
} crisp_inode_t; /* 64 bytes */

typedef struct {
    blk_dev_t  *dev;
    crisp_sb_t  sb;
    int         sb_dirty;
    uint32_t    last_alloc_blk;
    uint32_t    last_alloc_ino;
} crisp_state_t;

#define CRISPFS_MAX_MOUNTS  12

static crisp_state_t g_crisp_states[CRISPFS_MAX_MOUNTS];
static bool          g_crisp_used[CRISPFS_MAX_MOUNTS];
static uint8_t       g_sec_buf[512];
static uint8_t       g_ind_buf[512];
static uint8_t       g_dind_buf[512];
static uint8_t       g_tind_buf[512];
static uint8_t       g_ino_buf[512];
static blk_dev_t    *g_ino_dev;
static uint32_t      g_ino_blk;
static uint8_t       g_bm_cache[512];
static blk_dev_t    *g_bm_dev;
static uint32_t      g_bm_cache_blk;
static int           g_bm_cache_valid;
static int           g_bm_cache_dirty;
static blk_dev_t    *g_fresh_dev;
static uint32_t      g_fresh_blk;
static int           g_ind_defer;
static blk_dev_t    *g_ind_cache_dev;
static uint32_t      g_ind_cache_blk;
static int           g_ind_cache_dirty;

static int sb_sync(crisp_state_t *st)
{
    kmemset(g_sec_buf, 0, 512);
    kmemcpy(g_sec_buf, &st->sb, sizeof(st->sb));
    st->sb_dirty = 0;
    return blk_write(st->dev, 0, 1, g_sec_buf);
}

static void sb_mark(crisp_state_t *st)
{
    if (st)
        st->sb_dirty = 1;
}

static int inode_cache_load(crisp_state_t *st, uint32_t blk)
{
    if (g_ino_dev == st->dev && g_ino_blk == blk)
        return 0;
    if (blk_read(st->dev, blk, 1, g_ino_buf) != 0) {
        g_ino_dev = 0;
        g_ino_blk = 0;
        return -1;
    }
    g_ino_dev = st->dev;
    g_ino_blk = blk;
    return 0;
}

static int read_inode(crisp_state_t *st, uint32_t ino, crisp_inode_t *out)
{
    if (ino == 0 || ino > st->sb.inode_count)
        return -1;
    uint32_t idx = ino - 1U;
    uint32_t blk = st->sb.inode_table_blk + (idx / CRISPFS_INODES_BLK);
    uint32_t off = (idx % CRISPFS_INODES_BLK) * sizeof(crisp_inode_t);
    if (inode_cache_load(st, blk) != 0)
        return -1;
    kmemcpy(out, g_ino_buf + off, sizeof(*out));
    return 0;
}

static int write_inode(crisp_state_t *st, uint32_t ino, const crisp_inode_t *in)
{
    if (ino == 0 || ino > st->sb.inode_count)
        return -1;
    uint32_t idx = ino - 1U;
    uint32_t blk = st->sb.inode_table_blk + (idx / CRISPFS_INODES_BLK);
    uint32_t off = (idx % CRISPFS_INODES_BLK) * sizeof(crisp_inode_t);
    if (inode_cache_load(st, blk) != 0)
        return -1;
    kmemcpy(g_ino_buf + off, in, sizeof(*in));
    return blk_write(st->dev, blk, 1, g_ino_buf);
}

static void bm_cache_flush(void)
{
    if (g_bm_cache_valid && g_bm_cache_dirty && g_bm_dev) {
        blk_write(g_bm_dev, g_bm_cache_blk, 1, g_bm_cache);
        g_bm_cache_dirty = 0;
    }
}

static int bm_cache_load(crisp_state_t *st, uint32_t blk)
{
    if (g_bm_cache_valid && g_bm_dev == st->dev && g_bm_cache_blk == blk)
        return 0;
    bm_cache_flush();
    if (blk_read(st->dev, blk, 1, g_bm_cache) != 0) {
        g_bm_cache_valid = 0;
        g_bm_dev = 0;
        return -1;
    }
    g_bm_dev = st->dev;
    g_bm_cache_blk = blk;
    g_bm_cache_valid = 1;
    g_bm_cache_dirty = 0;
    return 0;
}

static void crispfs_cache_drop(blk_dev_t *dev)
{
    if (!dev)
        return;
    if (g_bm_dev == dev) {
        bm_cache_flush();
        g_bm_cache_valid = 0;
        g_bm_cache_dirty = 0;
        g_bm_dev = 0;
        g_bm_cache_blk = 0;
    }
    if (g_ino_dev == dev) {
        g_ino_dev = 0;
        g_ino_blk = 0;
    }
    if (g_fresh_dev == dev) {
        g_fresh_dev = 0;
        g_fresh_blk = 0;
    }
    if (g_ind_cache_dev == dev) {
        g_ind_cache_dev = NULL;
        g_ind_cache_blk = 0;
        g_ind_cache_dirty = 0;
    }
}

static int sb_flush(crisp_state_t *st)
{
    if (!st)
        return -1;
    bm_cache_flush();
    if (!st->sb_dirty)
        return 0;
    return sb_sync(st);
}

static uint32_t alloc_bitmap_bit(crisp_state_t *st, uint32_t bm_start, uint32_t max_bits, uint32_t min_bit, uint32_t *rover)
{
    uint32_t bm_blks = (max_bits + 4095U) / 4096U;
    uint32_t start_bit = (rover && *rover >= min_bit && *rover < max_bits) ? *rover : min_bit;
    uint32_t start_blk = start_bit / 4096U;

    for (uint32_t pass = 0; pass < bm_blks; pass++) {
        uint32_t b = start_blk + pass;
        if (b >= bm_blks)
            b -= bm_blks;
        uint32_t blk = bm_start + b;
        if (bm_cache_load(st, blk) != 0)
            return 0;
        for (uint32_t byte = 0; byte < 512; byte++) {
            if (g_bm_cache[byte] == 0xFF)
                continue;
            for (uint32_t bit = 0; bit < 8; bit++) {
                uint32_t idx = b * 4096U + byte * 8U + bit;
                if (idx < min_bit || idx >= max_bits)
                    continue;
                if (!(g_bm_cache[byte] & (1U << bit))) {
                    g_bm_cache[byte] |= (uint8_t)(1U << bit);
                    g_bm_cache_dirty = 1;
                    if (rover)
                        *rover = (idx + 1U < max_bits) ? (idx + 1U) : min_bit;
                    return idx;
                }
            }
        }
    }
    return 0;
}

static void free_bitmap_bit(crisp_state_t *st, uint32_t bm_start, uint32_t idx)
{
    uint32_t b = idx / 4096U;
    uint32_t byte = (idx % 4096U) / 8U;
    uint32_t bit = idx % 8U;
    uint32_t blk = bm_start + b;

    if (bm_cache_load(st, blk) != 0)
        return;
    g_bm_cache[byte] &= (uint8_t)~(1U << bit);
    g_bm_cache_dirty = 1;
}

static uint32_t alloc_block(crisp_state_t *st)
{
    uint32_t blk = alloc_bitmap_bit(st, st->sb.block_bitmap_blk,
                                    st->sb.total_blocks, st->sb.data_start_blk,
                                    &st->last_alloc_blk);
    if (blk) {
        if (st->sb.free_blocks > 0)
            st->sb.free_blocks--;
        sb_mark(st);
        g_fresh_dev = st->dev;
        g_fresh_blk = blk;
    }
    return blk;
}

static int read_block_or_fresh(crisp_state_t *st, uint32_t blk, void *buf)
{
    if (blk != 0 && g_fresh_dev == st->dev && blk == g_fresh_blk) {
        kmemset(buf, 0, 512);
        return 0;
    }
    return blk_read(st->dev, blk, 1, buf);
}

static int write_block(crisp_state_t *st, uint32_t blk, const void *buf)
{
    int r = blk_write(st->dev, blk, 1, buf);
    if (g_fresh_dev == st->dev && blk == g_fresh_blk) {
        g_fresh_dev = 0;
        g_fresh_blk = 0;
    }
    return r;
}

static void free_block(crisp_state_t *st, uint32_t blk)
{
    if (blk < st->sb.data_start_blk || blk >= st->sb.total_blocks)
        return;
    free_bitmap_bit(st, st->sb.block_bitmap_blk, blk);
    st->sb.free_blocks++;
}

static void bulk_free_begin(void)
{
    bm_cache_flush();
    g_bm_cache_valid = 0;
    g_bm_cache_dirty = 0;
    g_bm_dev = 0;
}

static void bulk_free_end(crisp_state_t *st)
{
    sb_flush(st);
}

static uint32_t alloc_inode(crisp_state_t *st)
{
    uint32_t idx = alloc_bitmap_bit(st, st->sb.inode_bitmap_blk,
                                    st->sb.inode_count, 1, &st->last_alloc_ino);
    if (idx == 0)
        return 0;
    if (st->sb.free_inodes > 0)
        st->sb.free_inodes--;
    sb_mark(st);
    return idx + 1U; /* 1-based inode number */
}

static void free_inode(crisp_state_t *st, uint32_t ino)
{
    if (ino <= 1 || ino > st->sb.inode_count)
        return;
    free_bitmap_bit(st, st->sb.inode_bitmap_blk, ino - 1U);
    st->sb.free_inodes++;
    sb_mark(st);
}

static uint16_t dir_rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void dir_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint16_t dirent_need(uint8_t name_len)
{
    uint16_t n = (uint16_t)(CRISPFS_DIRENT_HDR + name_len);
    return (uint16_t)((n + 1U) & ~1U);
}

static int dirent_valid(const uint8_t *blk, uint32_t off, uint16_t *rec_len)
{
    uint16_t rl;
    uint8_t nlen;
    if (off + CRISPFS_DIRENT_HDR > 512U)
        return 0;
    rl = dir_rd16(blk + off);
    if (rl == 0)
        return 0;
    if (rl < CRISPFS_DIRENT_MIN || (rl & 1U) || off + rl > 512U)
        return -1;
    nlen = blk[off + 5];
    if (dir_rd16(blk + off + 2) != 0) {
        if (nlen == 0 || (uint16_t)(CRISPFS_DIRENT_HDR + nlen) > rl)
            return -1;
    } else if (nlen != 0 && (uint16_t)(CRISPFS_DIRENT_HDR + nlen) > rl) {
        return -1;
    }
    *rec_len = rl;
    return 1;
}

static int dirent_name_eq(const uint8_t *blk, uint32_t off, const char *want)
{
    uint8_t nlen = blk[off + 5];
    size_t wlen = kstrlen(want);
    if (wlen != nlen)
        return 0;
    return kmemcmp(blk + off + 6, want, nlen) == 0;
}

static void dirent_copy_name(char *out, const uint8_t *blk, uint32_t off)
{
    uint8_t nlen = blk[off + 5];
    kmemcpy(out, blk + off + 6, nlen);
    out[nlen] = '\0';
}

static void dirent_write(uint8_t *blk, uint32_t off, uint16_t rec_len,
                         uint16_t ino, uint8_t type, const char *name, uint8_t name_len)
{
    dir_wr16(blk + off, rec_len);
    dir_wr16(blk + off + 2, ino);
    blk[off + 4] = type;
    blk[off + 5] = name_len;
    kmemset(blk + off + CRISPFS_DIRENT_HDR, 0, rec_len - CRISPFS_DIRENT_HDR);
    if (name && name_len)
        kmemcpy(blk + off + CRISPFS_DIRENT_HDR, name, name_len);
}

static void ind_cache_flush(crisp_state_t *st)
{
    if (g_ind_cache_dirty && g_ind_cache_dev == st->dev && g_ind_cache_blk != 0) {
        write_block(st, g_ind_cache_blk, g_ind_buf);
        g_ind_cache_dirty = 0;
    }
}

static int ind_cache_load(crisp_state_t *st, uint32_t blk)
{
    if (g_ind_defer && g_ind_cache_dev == st->dev && g_ind_cache_blk == blk)
        return 0;
    ind_cache_flush(st);
    if (read_block_or_fresh(st, blk, g_ind_buf) != 0) {
        g_ind_cache_dev = NULL;
        g_ind_cache_blk = 0;
        g_ind_cache_dirty = 0;
        return -1;
    }
    if (g_ind_defer) {
        g_ind_cache_dev = st->dev;
        g_ind_cache_blk = blk;
        g_ind_cache_dirty = 0;
    }
    return 0;
}

static void ind_cache_mark_or_write(crisp_state_t *st, uint32_t blk)
{
    if (g_ind_defer && g_ind_cache_dev == st->dev && g_ind_cache_blk == blk) {
        g_ind_cache_dirty = 1;
        if (g_fresh_dev == st->dev && blk == g_fresh_blk) {
            g_fresh_dev = 0;
            g_fresh_blk = 0;
        }
    } else {
        write_block(st, blk, g_ind_buf);
    }
}

static uint32_t inode_get_block(crisp_state_t *st, crisp_inode_t *in, uint32_t lblk, bool allocate)
{
    if (lblk < CRISPFS_DIRECT) {
        if (in->direct[lblk] == 0 && allocate)
            in->direct[lblk] = alloc_block(st);
        return in->direct[lblk];
    }

    lblk -= CRISPFS_DIRECT;
    if (lblk < CRISPFS_PTRS_BLK) {
        if (in->indirect == 0) {
            if (!allocate)
                return 0;
            in->indirect = alloc_block(st);
            if (in->indirect == 0)
                return 0;
        }

        if (ind_cache_load(st, in->indirect) != 0)
            return 0;
        uint32_t *ptrs = (uint32_t *)g_ind_buf;
        if (ptrs[lblk] == 0 && allocate) {
            uint32_t nb = alloc_block(st);
            if (nb == 0)
                return 0;
            ptrs[lblk] = nb;
            ind_cache_mark_or_write(st, in->indirect);
        }
        return ptrs[lblk];
    }

    lblk -= CRISPFS_PTRS_BLK;
    if (lblk < CRISPFS_DINDIR_LB) {
        if (in->dindirect == 0) {
            if (!allocate)
                return 0;
            in->dindirect = alloc_block(st);
            if (in->dindirect == 0)
                return 0;
        }

        if (read_block_or_fresh(st, in->dindirect, g_dind_buf) != 0)
            return 0;
        uint32_t *dptrs = (uint32_t *)g_dind_buf;
        uint32_t i1 = lblk / CRISPFS_PTRS_BLK;
        uint32_t i2 = lblk % CRISPFS_PTRS_BLK;
        if (dptrs[i1] == 0) {
            if (!allocate)
                return 0;
            uint32_t ib = alloc_block(st);
            if (ib == 0)
                return 0;
            dptrs[i1] = ib;
            write_block(st, in->dindirect, g_dind_buf);
        }

        if (ind_cache_load(st, dptrs[i1]) != 0)
            return 0;
        uint32_t *ptrs = (uint32_t *)g_ind_buf;
        if (ptrs[i2] == 0 && allocate) {
            uint32_t nb = alloc_block(st);
            if (nb == 0)
                return 0;
            ptrs[i2] = nb;
            ind_cache_mark_or_write(st, dptrs[i1]);
        }
        return ptrs[i2];
    }

    lblk -= CRISPFS_DINDIR_LB;
    if (lblk >= CRISPFS_TINDIR_LB)
        return 0;

    if (in->tindirect == 0) {
        if (!allocate)
            return 0;
        in->tindirect = alloc_block(st);
        if (in->tindirect == 0)
            return 0;
    }

    if (read_block_or_fresh(st, in->tindirect, g_tind_buf) != 0)
        return 0;
    uint32_t *tptrs = (uint32_t *)g_tind_buf;
    uint32_t i0 = lblk / CRISPFS_DINDIR_LB;
    uint32_t rem = lblk % CRISPFS_DINDIR_LB;
    uint32_t i1 = rem / CRISPFS_PTRS_BLK;
    uint32_t i2 = rem % CRISPFS_PTRS_BLK;
    if (tptrs[i0] == 0) {
        if (!allocate)
            return 0;
        uint32_t db = alloc_block(st);
        if (db == 0)
            return 0;
        tptrs[i0] = db;
        write_block(st, in->tindirect, g_tind_buf);
    }

    if (read_block_or_fresh(st, tptrs[i0], g_dind_buf) != 0)
        return 0;
    uint32_t *dptrs = (uint32_t *)g_dind_buf;
    if (dptrs[i1] == 0) {
        if (!allocate)
            return 0;
        uint32_t ib = alloc_block(st);
        if (ib == 0)
            return 0;
        dptrs[i1] = ib;
        write_block(st, tptrs[i0], g_dind_buf);
    }

    if (ind_cache_load(st, dptrs[i1]) != 0)
        return 0;
    uint32_t *ptrs = (uint32_t *)g_ind_buf;
    if (ptrs[i2] == 0 && allocate) {
        uint32_t nb = alloc_block(st);
        if (nb == 0)
            return 0;
        ptrs[i2] = nb;
        ind_cache_mark_or_write(st, dptrs[i1]);
    }
    return ptrs[i2];
}

static void inode_clear_block(crisp_state_t *st, crisp_inode_t *in, uint32_t lblk)
{
    if (lblk < CRISPFS_DIRECT) {
        in->direct[lblk] = 0;
        return;
    }
    lblk -= CRISPFS_DIRECT;
    if (lblk < CRISPFS_PTRS_BLK) {
        if (!in->indirect)
            return;
        if (blk_read(st->dev, in->indirect, 1, g_ind_buf) != 0)
            return;
        ((uint32_t *)g_ind_buf)[lblk] = 0;
        blk_write(st->dev, in->indirect, 1, g_ind_buf);
        return;
    }
    lblk -= CRISPFS_PTRS_BLK;
    if (lblk < CRISPFS_DINDIR_LB) {
        if (!in->dindirect)
            return;
        if (blk_read(st->dev, in->dindirect, 1, g_dind_buf) != 0)
            return;
        uint32_t i1 = lblk / CRISPFS_PTRS_BLK;
        uint32_t i2 = lblk % CRISPFS_PTRS_BLK;
        uint32_t ib = ((uint32_t *)g_dind_buf)[i1];
        if (!ib)
            return;
        if (blk_read(st->dev, ib, 1, g_ind_buf) != 0)
            return;
        ((uint32_t *)g_ind_buf)[i2] = 0;
        blk_write(st->dev, ib, 1, g_ind_buf);
        return;
    }
    lblk -= CRISPFS_DINDIR_LB;
    if (lblk >= CRISPFS_TINDIR_LB || !in->tindirect)
        return;
    if (blk_read(st->dev, in->tindirect, 1, g_tind_buf) != 0)
        return;
    uint32_t i0 = lblk / CRISPFS_DINDIR_LB;
    uint32_t rem = lblk % CRISPFS_DINDIR_LB;
    uint32_t db = ((uint32_t *)g_tind_buf)[i0];
    if (!db)
        return;
    if (blk_read(st->dev, db, 1, g_dind_buf) != 0)
        return;
    uint32_t i1 = rem / CRISPFS_PTRS_BLK;
    uint32_t i2 = rem % CRISPFS_PTRS_BLK;
    uint32_t ib = ((uint32_t *)g_dind_buf)[i1];
    if (!ib)
        return;
    if (blk_read(st->dev, ib, 1, g_ind_buf) != 0)
        return;
    ((uint32_t *)g_ind_buf)[i2] = 0;
    blk_write(st->dev, ib, 1, g_ind_buf);
}

static int dir_lookup_in(crisp_state_t *st, uint32_t dir_ino, const char *name, uint32_t *out_ino)
{
    crisp_inode_t dir;
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;

    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        uint32_t off = 0;
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        while (off < 512U) {
            uint16_t rec_len = 0;
            int vr = dirent_valid(g_sec_buf, off, &rec_len);
            if (vr <= 0)
                break;
            if (dir_rd16(g_sec_buf + off + 2) != 0 && dirent_name_eq(g_sec_buf, off, name)) {
                *out_ino = dir_rd16(g_sec_buf + off + 2);
                return 0;
            }
            off += rec_len;
        }
    }
    return -1;
}

static int inode_read_bytes(crisp_state_t *st, uint32_t ino, void *buf, uint32_t cap)
{
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;
    uint32_t n = in.size < cap ? in.size : cap;
    uint8_t *dst = (uint8_t *)buf;
    uint32_t done = 0;
    while (done < n) {
        uint32_t lblk = done >> 9;
        uint32_t boff = done & 511U;
        uint32_t chunk = 512U - boff;
        if (chunk > n - done)
            chunk = n - done;
        uint32_t pblk = inode_get_block(st, &in, lblk, false);
        if (!pblk)
            break;
        if (blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            return -1;
        kmemcpy(dst + done, g_sec_buf + boff, chunk);
        done += chunk;
    }
    return (int)done;
}

/* Path walk buffers live in BSS: spawn already runs near the caller stack limit,
 * and a recursive follow used to put ~1.5 KB of path arrays on that stack. */
static char g_resolve_path[VFS_MAX_PATH];
static char g_resolve_target[VFS_MAX_PATH];
static char g_resolve_next[VFS_MAX_PATH];

static int resolve_ino(crisp_state_t *st, const char *rel, uint32_t *out_ino)
{
    int depth;

    if (!rel || !out_ino)
        return -1;
    kstrncpy(g_resolve_path, rel, sizeof(g_resolve_path) - 1);
    g_resolve_path[sizeof(g_resolve_path) - 1] = '\0';

    for (depth = 0; depth < 8; depth++) {
        uint32_t cur = 1; /* root inode */
        const char *p = g_resolve_path;
        int followed = 0;

        while (*p == '/')
            p++;

        while (*p) {
            char comp[VFS_MAX_NAME];
            size_t len = 0;
            uint32_t next = 0;
            crisp_inode_t in;

            while (*p && *p != '/' && len < VFS_MAX_NAME - 1)
                comp[len++] = *p++;
            comp[len] = '\0';
            while (*p && *p != '/')
                p++;
            while (*p == '/')
                p++;

            if (dir_lookup_in(st, cur, comp, &next) != 0)
                return -1;
            if (read_inode(st, next, &in) != 0)
                return -1;
            if (S_ISLNK(in.mode)) {
                int n = inode_read_bytes(st, next, g_resolve_target,
                                         sizeof(g_resolve_target) - 1);
                size_t jl;
                if (n < 0)
                    return -1;
                g_resolve_target[n] = '\0';
                if (g_resolve_target[0] == '/') {
                    kstrncpy(g_resolve_next, g_resolve_target, sizeof(g_resolve_next) - 1);
                } else {
                    /* Relative targets stay volume-local; join is still a TODO. */
                    kstrncpy(g_resolve_next, g_resolve_target, sizeof(g_resolve_next) - 1);
                }
                g_resolve_next[sizeof(g_resolve_next) - 1] = '\0';
                if (*p) {
                    jl = kstrlen(g_resolve_next);
                    if (jl + 1 + kstrlen(p) < sizeof(g_resolve_next)) {
                        g_resolve_next[jl] = '/';
                        kstrcpy(g_resolve_next + jl + 1, p);
                    }
                }
                kstrncpy(g_resolve_path, g_resolve_next, sizeof(g_resolve_path) - 1);
                g_resolve_path[sizeof(g_resolve_path) - 1] = '\0';
                followed = 1;
                break;
            }
            cur = next;
        }

        if (!followed) {
            *out_ino = cur;
            return 0;
        }
    }
    return -1;
}

static int split_parent(crisp_state_t *st, const char *rel, uint32_t *parent_ino, char *leaf)
{
    char copy[VFS_MAX_PATH];
    kstrncpy(copy, rel, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    size_t len = kstrlen(copy);
    while (len > 1 && copy[len - 1] == '/')
        copy[--len] = '\0';

    char *slash = kstrrchr(copy, '/');
    if (!slash) {
        *parent_ino = 1;
        kstrncpy(leaf, copy, VFS_MAX_NAME - 1);
        leaf[VFS_MAX_NAME - 1] = '\0';
        return leaf[0] ? 0 : -1;
    }

    kstrncpy(leaf, slash + 1, VFS_MAX_NAME - 1);
    leaf[VFS_MAX_NAME - 1] = '\0';
    if (leaf[0] == '\0')
        return -1;

    if (slash == copy) {
        *parent_ino = 1;
        return 0;
    }
    *slash = '\0';
    return resolve_ino(st, copy, parent_ino);
}

static int dir_add_entry(crisp_state_t *st, uint32_t dir_ino, const char *name, uint32_t child_ino, uint8_t type)
{
    crisp_inode_t dir;
    size_t nlen;
    uint16_t need;
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;
    nlen = kstrlen(name);
    if (nlen == 0 || nlen > 255U)
        return -1;
    need = dirent_need((uint8_t)nlen);

    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        uint32_t off = 0;
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        while (off < 512U) {
            uint16_t rec_len = 0;
            uint16_t slot_ino;
            int vr = dirent_valid(g_sec_buf, off, &rec_len);
            if (vr < 0)
                break;
            if (vr == 0) {
                uint16_t remain = (uint16_t)(512U - off);
                if (remain >= need) {
                    uint16_t used = need;
                    if ((uint16_t)(remain - need) < CRISPFS_DIRENT_MIN)
                        used = remain;
                    dirent_write(g_sec_buf, off, used, (uint16_t)child_ino, type, name, (uint8_t)nlen);
                    if (used < remain)
                        dirent_write(g_sec_buf, off + used, (uint16_t)(remain - used), 0, 0, NULL, 0);
                    return blk_write(st->dev, pblk, 1, g_sec_buf);
                }
                break;
            }
            slot_ino = dir_rd16(g_sec_buf + off + 2);
            if (slot_ino == 0 && rec_len >= need) {
                uint16_t leftover = (uint16_t)(rec_len - need);
                uint16_t used = need;
                if (leftover < CRISPFS_DIRENT_MIN)
                    used = rec_len;
                dirent_write(g_sec_buf, off, used, (uint16_t)child_ino, type, name, (uint8_t)nlen);
                if (used < rec_len)
                    dirent_write(g_sec_buf, off + used, leftover, 0, 0, NULL, 0);
                return blk_write(st->dev, pblk, 1, g_sec_buf);
            }
            off += rec_len;
        }
    }

    {
        uint32_t pblk = inode_get_block(st, &dir, nblks, true);
        uint16_t used = need;
        if (!pblk)
            return -1;
        dir.size = (nblks + 1U) * 512U;
        if (write_inode(st, dir_ino, &dir) != 0)
            return -1;
        if (read_block_or_fresh(st, pblk, g_sec_buf) != 0)
            return -1;
        if ((uint16_t)(512U - need) < CRISPFS_DIRENT_MIN)
            used = 512;
        dirent_write(g_sec_buf, 0, used, (uint16_t)child_ino, type, name, (uint8_t)nlen);
        if (used < 512U)
            dirent_write(g_sec_buf, used, (uint16_t)(512U - used), 0, 0, NULL, 0);
        if (write_block(st, pblk, g_sec_buf) != 0)
            return -1;
        sb_flush(st);
        return 0;
    }
}

static int crispfs_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    if (!dev)
        return -1;
    if (blk_read(dev, 0, 1, g_sec_buf) != 0)
        return -1;

    crisp_sb_t *sb = (crisp_sb_t *)g_sec_buf;
    if (kmemcmp(sb->magic, CRISPFS_MAGIC, 8) != 0)
        return -1;

    int slot = -1;
    for (int i = 0; i < CRISPFS_MAX_MOUNTS; i++) {
        if (!g_crisp_used[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;

    g_crisp_used[slot] = true;
    g_crisp_states[slot].dev = dev;
    g_crisp_states[slot].sb = *sb;
    g_crisp_states[slot].sb_dirty = 0;
    mnt->fs_data = &g_crisp_states[slot];
    return 0;
}

static int crispfs_umount(vfs_mount_t *mnt)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    if (!st)
        return 0;
    sb_flush(st);
    crispfs_cache_drop(st->dev);
    for (int i = 0; i < CRISPFS_MAX_MOUNTS; i++) {
        if (&g_crisp_states[i] == st) {
            g_crisp_used[i] = false;
            mnt->fs_data = NULL;
            break;
        }
    }
    return 0;
}

static int crispfs_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st_out)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t ino = 0;
    if (resolve_ino(st, rel, &ino) != 0)
        return -1;

    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;

    st_out->ino = ino;
    st_out->mode = in.mode;
    st_out->links = in.links;
    st_out->size = in.size;
    st_out->mtime = in.mtime;
    return 0;
}

static int crispfs_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t dir_ino = 0;
    if (resolve_ino(st, rel, &dir_ino) != 0)
        return -1;

    crisp_inode_t dir;
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;

    uint32_t seen = 0;
    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        uint32_t off = 0;
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        while (off < 512U) {
            uint16_t rec_len = 0;
            uint16_t child_ino;
            int vr = dirent_valid(g_sec_buf, off, &rec_len);
            if (vr <= 0)
                break;
            child_ino = dir_rd16(g_sec_buf + off + 2);
            if (child_ino != 0) {
                if (seen == index) {
                    crisp_inode_t child;
                    dirent_copy_name(out->name, g_sec_buf, off);
                    out->ino = child_ino;
                    if (read_inode(st, child_ino, &child) == 0) {
                        out->mode = child.mode;
                        out->size = child.size;
                        out->mtime = child.mtime;
                    } else {
                        out->mode = S_IFREG | 0644U;
                        out->size = 0;
                        out->mtime = 0;
                    }
                    return 0;
                }
                seen++;
            }
            off += rec_len;
        }
    }
    return -1;
}

static int crispfs_readdir_batch(vfs_mount_t *mnt, const char *rel, uint32_t start_index,
                                 vfs_dirent_t *out, uint32_t max_count)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t dir_ino = 0;
    if (resolve_ino(st, rel, &dir_ino) != 0)
        return -1;

    crisp_inode_t dir;
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;

    uint32_t seen = 0;
    uint32_t got = 0;
    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks && got < max_count; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        {
            uint32_t off = 0;
            while (off < 512U && got < max_count) {
                uint16_t rec_len = 0;
                uint16_t child_ino;
                int vr = dirent_valid(g_sec_buf, off, &rec_len);
                if (vr <= 0)
                    break;
                child_ino = dir_rd16(g_sec_buf + off + 2);
                if (child_ino != 0) {
                    if (seen >= start_index) {
                        vfs_dirent_t *dst = &out[got++];
                        crisp_inode_t child;
                        dirent_copy_name(dst->name, g_sec_buf, off);
                        dst->ino = child_ino;
                        if (read_inode(st, child_ino, &child) == 0) {
                            dst->mode = child.mode;
                            dst->size = child.size;
                            dst->mtime = child.mtime;
                        } else {
                            dst->mode = (g_sec_buf[off + 4] == 2) ? (S_IFDIR | 0755U) : (S_IFREG | 0644U);
                            dst->size = 0;
                            dst->mtime = 0;
                        }
                    }
                    seen++;
                }
                off += rec_len;
            }
        }
    }
    return (int)got;
}

static uint32_t inode_lookup_block_cached(crisp_state_t *st, const crisp_inode_t *in,
                                          uint32_t lblk, bool *ind_loaded, uint32_t *ind_blk,
                                          bool *dind_loaded, uint32_t *dind_blk,
                                          bool *tind_loaded)
{
    if (lblk < CRISPFS_DIRECT)
        return in->direct[lblk];
    lblk -= CRISPFS_DIRECT;
    if (lblk < CRISPFS_PTRS_BLK) {
        if (in->indirect == 0)
            return 0;
        if (!*ind_loaded || *ind_blk != in->indirect) {
            if (blk_read(st->dev, in->indirect, 1, g_ind_buf) != 0)
                return 0;
            *ind_loaded = true;
            *ind_blk = in->indirect;
        }
        return ((const uint32_t *)g_ind_buf)[lblk];
    }
    lblk -= CRISPFS_PTRS_BLK;
    if (lblk < CRISPFS_DINDIR_LB) {
        if (in->dindirect == 0)
            return 0;
        if (!*dind_loaded || *dind_blk != in->dindirect) {
            if (blk_read(st->dev, in->dindirect, 1, g_dind_buf) != 0)
                return 0;
            *dind_loaded = true;
            *dind_blk = in->dindirect;
        }
        {
            uint32_t i1 = lblk / CRISPFS_PTRS_BLK;
            uint32_t i2 = lblk % CRISPFS_PTRS_BLK;
            uint32_t ib = ((const uint32_t *)g_dind_buf)[i1];
            if (!ib)
                return 0;
            if (!*ind_loaded || *ind_blk != ib) {
                if (blk_read(st->dev, ib, 1, g_ind_buf) != 0)
                    return 0;
                *ind_loaded = true;
                *ind_blk = ib;
            }
            return ((const uint32_t *)g_ind_buf)[i2];
        }
    }
    lblk -= CRISPFS_DINDIR_LB;
    if (lblk >= CRISPFS_TINDIR_LB || in->tindirect == 0)
        return 0;
    if (!*tind_loaded) {
        if (blk_read(st->dev, in->tindirect, 1, g_tind_buf) != 0)
            return 0;
        *tind_loaded = true;
    }
    {
        uint32_t i0 = lblk / CRISPFS_DINDIR_LB;
        uint32_t rem = lblk % CRISPFS_DINDIR_LB;
        uint32_t db = ((const uint32_t *)g_tind_buf)[i0];
        uint32_t i1;
        uint32_t i2;
        uint32_t ib;
        if (!db)
            return 0;
        if (!*dind_loaded || *dind_blk != db) {
            if (blk_read(st->dev, db, 1, g_dind_buf) != 0)
                return 0;
            *dind_loaded = true;
            *dind_blk = db;
        }
        i1 = rem / CRISPFS_PTRS_BLK;
        i2 = rem % CRISPFS_PTRS_BLK;
        ib = ((const uint32_t *)g_dind_buf)[i1];
        if (!ib)
            return 0;
        if (!*ind_loaded || *ind_blk != ib) {
            if (blk_read(st->dev, ib, 1, g_ind_buf) != 0)
                return 0;
            *ind_loaded = true;
            *ind_blk = ib;
        }
        return ((const uint32_t *)g_ind_buf)[i2];
    }
}

static int crispfs_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;

    if (offset >= in.size)
        return 0;
    if (offset + len > in.size)
        len = in.size - offset;

    uint8_t *dst = (uint8_t *)buf;
    uint32_t done = 0;
    bool ind_loaded = false;
    bool dind_loaded = false;
    bool tind_loaded = false;
    uint32_t ind_blk = 0;
    uint32_t dind_blk = 0;

    while (done < len) {
        uint32_t pos = offset + done;
        uint32_t lblk = pos >> 9;
        uint32_t boff = pos & 511U;
        uint32_t rem = len - done;

        /* Fast path: coalesce contiguous full-sector reads directly into dst */
        if (boff == 0 && rem >= 512U) {
            uint32_t first_pblk = inode_lookup_block_cached(st, &in, lblk, &ind_loaded, &ind_blk, &dind_loaded, &dind_blk, &tind_loaded);
            if (first_pblk != 0) {
                uint32_t max_run = rem >> 9;
                if (max_run > 32U)
                    max_run = 32U;
                uint32_t run = 1U;
                while (run < max_run) {
                    uint32_t next_pblk = inode_lookup_block_cached(st, &in, lblk + run, &ind_loaded, &ind_blk, &dind_loaded, &dind_blk, &tind_loaded);
                    if (next_pblk != first_pblk + run)
                        break;
                    run++;
                }
                if (blk_read(st->dev, first_pblk, run, dst + done) != 0)
                    return done > 0 ? (int)done : -1;
                done += run << 9;
                continue;
            }
        }

        uint32_t chunk = 512U - boff;
        if (chunk > rem)
            chunk = rem;

        uint32_t pblk = inode_lookup_block_cached(st, &in, lblk, &ind_loaded, &ind_blk, &dind_loaded, &dind_blk, &tind_loaded);
        if (pblk == 0) {
            kmemset(dst + done, 0, chunk);
        } else {
            if (blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
                return done > 0 ? (int)done : -1;
            kmemcpy(dst + done, g_sec_buf + boff, chunk);
        }
        done += chunk;
    }
    return (int)done;
}

static int crispfs_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;

    const uint8_t *src = (const uint8_t *)buf;
    uint32_t done = 0;
    g_ind_defer = 1;
    g_ind_cache_dev = NULL;
    g_ind_cache_blk = 0;
    g_ind_cache_dirty = 0;
    while (done < len) {
        uint32_t pos = offset + done;
        uint32_t lblk = pos >> 9;
        uint32_t boff = pos & 511U;
        uint32_t rem = len - done;

        /* Fast path: coalesce contiguous full-sector writes. */
        if (boff == 0 && rem >= 512U) {
            uint32_t first_pblk = inode_get_block(st, &in, lblk, true);
            uint32_t max_run, run;
            if (first_pblk == 0)
                break;
            max_run = rem >> 9;
            if (max_run > 32U)
                max_run = 32U;
            run = 1U;
            while (run < max_run) {
                uint32_t next_pblk = inode_get_block(st, &in, lblk + run, true);
                if (next_pblk != first_pblk + run)
                    break;
                run++;
            }
            if (blk_write(st->dev, first_pblk, run, src + done) != 0)
                break;
            if (g_fresh_dev == st->dev &&
                g_fresh_blk >= first_pblk && g_fresh_blk < first_pblk + run) {
                g_fresh_dev = 0;
                g_fresh_blk = 0;
            }
            done += run << 9;
            continue;
        }

        {
            uint32_t chunk = 512U - boff;
            uint32_t pblk;
            if (chunk > rem)
                chunk = rem;
            pblk = inode_get_block(st, &in, lblk, true);
            if (pblk == 0)
                break;
            if (read_block_or_fresh(st, pblk, g_sec_buf) != 0)
                break;
            kmemcpy(g_sec_buf + boff, src + done, chunk);
            if (write_block(st, pblk, g_sec_buf) != 0)
                break;
            done += chunk;
        }
    }

    ind_cache_flush(st);
    g_ind_defer = 0;
    g_ind_cache_dev = NULL;
    g_ind_cache_blk = 0;

    if (offset + done > in.size)
        in.size = offset + done;
    in.mtime = via_get_seconds();
    write_inode(st, ino, &in);
    sb_mark(st);
    bm_cache_flush();
    return (int)done;
}

static void free_ind_all(crisp_state_t *st, uint32_t ib)
{
    uint32_t i;
    if (!ib)
        return;
    if (blk_read(st->dev, ib, 1, g_ind_buf) == 0) {
        const uint32_t *ptrs = (const uint32_t *)g_ind_buf;
        for (i = 0; i < CRISPFS_PTRS_BLK; i++) {
            if (ptrs[i])
                free_block(st, ptrs[i]);
        }
    }
    free_block(st, ib);
}

static void free_dind_all(crisp_state_t *st, uint32_t dind)
{
    uint32_t i;
    if (!dind)
        return;
    if (blk_read(st->dev, dind, 1, g_dind_buf) == 0) {
        for (i = 0; i < CRISPFS_PTRS_BLK; i++) {
            uint32_t ib = ((const uint32_t *)g_dind_buf)[i];
            if (ib)
                free_ind_all(st, ib);
        }
    }
    free_block(st, dind);
}

static void free_tind_all(crisp_state_t *st, uint32_t tind)
{
    uint32_t i;
    if (!tind)
        return;
    if (blk_read(st->dev, tind, 1, g_tind_buf) == 0) {
        for (i = 0; i < CRISPFS_PTRS_BLK; i++) {
            uint32_t db = ((const uint32_t *)g_tind_buf)[i];
            if (db)
                free_dind_all(st, db);
        }
    }
    free_block(st, tind);
}

static void free_dind_tree(crisp_state_t *st, uint32_t dind)
{
    uint32_t copy[CRISPFS_PTRS_BLK];
    uint32_t i;
    if (!dind)
        return;
    if (blk_read(st->dev, dind, 1, g_dind_buf) == 0) {
        kmemcpy(copy, g_dind_buf, sizeof(copy));
        for (i = 0; i < CRISPFS_PTRS_BLK; i++) {
            if (copy[i])
                free_block(st, copy[i]);
        }
    }
    free_block(st, dind);
}

static void free_tind_tree(crisp_state_t *st, uint32_t tind)
{
    uint32_t copy[CRISPFS_PTRS_BLK];
    uint32_t i;
    if (!tind)
        return;
    if (blk_read(st->dev, tind, 1, g_tind_buf) == 0) {
        kmemcpy(copy, g_tind_buf, sizeof(copy));
        for (i = 0; i < CRISPFS_PTRS_BLK; i++) {
            if (copy[i])
                free_dind_tree(st, copy[i]);
        }
    }
    free_block(st, tind);
}

static int crispfs_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;

    if (new_size < in.size) {
        uint32_t keep = (new_size + 511U) / 512U;
        uint32_t old_n = (in.size + 511U) / 512U;
        uint32_t lblk;
        if (old_n > CRISPFS_MAX_LBLK)
            old_n = CRISPFS_MAX_LBLK;
        if (new_size == 0) {
            bulk_free_begin();
            for (lblk = 0; lblk < CRISPFS_DIRECT; lblk++) {
                if (in.direct[lblk]) {
                    free_block(st, in.direct[lblk]);
                    in.direct[lblk] = 0;
                }
            }
            if (in.indirect) {
                free_ind_all(st, in.indirect);
                in.indirect = 0;
            }
            if (in.dindirect) {
                free_dind_all(st, in.dindirect);
                in.dindirect = 0;
            }
            if (in.tindirect) {
                free_tind_all(st, in.tindirect);
                in.tindirect = 0;
            }
            bulk_free_end(st);
            in.size = 0;
            in.mtime = via_get_seconds();
            return write_inode(st, ino, &in);
        }
        for (lblk = keep; lblk < old_n; lblk++) {
            uint32_t pblk = inode_get_block(st, &in, lblk, false);
            if (pblk)
                free_block(st, pblk);
            inode_clear_block(st, &in, lblk);
        }
        if (keep <= CRISPFS_DIRECT) {
            if (in.indirect) {
                free_block(st, in.indirect);
                in.indirect = 0;
            }
            if (in.dindirect) {
                free_dind_tree(st, in.dindirect);
                in.dindirect = 0;
            }
            if (in.tindirect) {
                free_tind_tree(st, in.tindirect);
                in.tindirect = 0;
            }
        } else if (keep <= CRISPFS_DIRECT + CRISPFS_PTRS_BLK) {
            if (in.dindirect) {
                free_dind_tree(st, in.dindirect);
                in.dindirect = 0;
            }
            if (in.tindirect) {
                free_tind_tree(st, in.tindirect);
                in.tindirect = 0;
            }
        } else if (keep <= CRISPFS_DIRECT + CRISPFS_PTRS_BLK + CRISPFS_DINDIR_LB) {
            if (in.dindirect) {
                uint32_t first_drop = keep - CRISPFS_DIRECT - CRISPFS_PTRS_BLK;
                uint32_t first_i1 = (first_drop + CRISPFS_PTRS_BLK - 1U) / CRISPFS_PTRS_BLK;
                if (blk_read(st->dev, in.dindirect, 1, g_dind_buf) == 0) {
                    uint32_t copy[CRISPFS_PTRS_BLK];
                    uint32_t i;
                    int dirty = 0;
                    kmemcpy(copy, g_dind_buf, sizeof(copy));
                    for (i = first_i1; i < CRISPFS_PTRS_BLK; i++) {
                        if (copy[i]) {
                            free_block(st, copy[i]);
                            copy[i] = 0;
                            dirty = 1;
                        }
                    }
                    if (dirty) {
                        kmemcpy(g_dind_buf, copy, sizeof(copy));
                        blk_write(st->dev, in.dindirect, 1, g_dind_buf);
                    }
                }
            }
            if (in.tindirect) {
                free_tind_tree(st, in.tindirect);
                in.tindirect = 0;
            }
        } else if (in.tindirect) {
            uint32_t first_drop = keep - CRISPFS_DIRECT - CRISPFS_PTRS_BLK - CRISPFS_DINDIR_LB;
            uint32_t i0 = first_drop / CRISPFS_DINDIR_LB;
            uint32_t rem = first_drop % CRISPFS_DINDIR_LB;
            uint32_t first_full = rem ? (i0 + 1U) : i0;
            if (blk_read(st->dev, in.tindirect, 1, g_tind_buf) == 0) {
                uint32_t tcopy[CRISPFS_PTRS_BLK];
                uint32_t i;
                int tdirty = 0;
                kmemcpy(tcopy, g_tind_buf, sizeof(tcopy));
                if (rem && tcopy[i0]) {
                    uint32_t first_i1 = (rem + CRISPFS_PTRS_BLK - 1U) / CRISPFS_PTRS_BLK;
                    if (blk_read(st->dev, tcopy[i0], 1, g_dind_buf) == 0) {
                        uint32_t dcopy[CRISPFS_PTRS_BLK];
                        uint32_t j;
                        int ddirty = 0;
                        kmemcpy(dcopy, g_dind_buf, sizeof(dcopy));
                        for (j = first_i1; j < CRISPFS_PTRS_BLK; j++) {
                            if (dcopy[j]) {
                                free_block(st, dcopy[j]);
                                dcopy[j] = 0;
                                ddirty = 1;
                            }
                        }
                        if (ddirty) {
                            kmemcpy(g_dind_buf, dcopy, sizeof(dcopy));
                            blk_write(st->dev, tcopy[i0], 1, g_dind_buf);
                        }
                    }
                }
                for (i = first_full; i < CRISPFS_PTRS_BLK; i++) {
                    if (tcopy[i]) {
                        free_dind_tree(st, tcopy[i]);
                        tcopy[i] = 0;
                        tdirty = 1;
                    }
                }
                if (tdirty) {
                    kmemcpy(g_tind_buf, tcopy, sizeof(tcopy));
                    blk_write(st->dev, in.tindirect, 1, g_tind_buf);
                }
            }
        }
        if (new_size > 0 && (new_size & 511U) != 0) {
            uint32_t last = keep - 1U;
            uint32_t pblk = inode_get_block(st, &in, last, false);
            if (pblk && blk_read(st->dev, pblk, 1, g_sec_buf) == 0) {
                kmemset(g_sec_buf + (new_size & 511U), 0, 512U - (new_size & 511U));
                blk_write(st->dev, pblk, 1, g_sec_buf);
            }
        }
    }
    in.size = new_size;
    in.mtime = via_get_seconds();
    if (write_inode(st, ino, &in) != 0)
        return -1;
    sb_flush(st);
    return 0;
}

static int crispfs_create(vfs_mount_t *mnt, const char *rel, uint16_t mode, uint32_t *out_ino)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t parent_ino = 0;
    char leaf[VFS_MAX_NAME];
    if (split_parent(st, rel, &parent_ino, leaf) != 0)
        return -1;

    uint32_t existing = 0;
    if (dir_lookup_in(st, parent_ino, leaf, &existing) == 0)
        return -1; /* already exists */

    uint32_t ino = alloc_inode(st);
    if (ino == 0)
        return -1;

    crisp_inode_t in;
    kmemset(&in, 0, sizeof(in));
    in.mode = mode;
    in.links = S_ISDIR(mode) ? 2 : 1;
    in.mtime = via_get_seconds();
    if (write_inode(st, ino, &in) != 0)
        return -1;

    if (S_ISDIR(mode)) {
        dir_add_entry(st, ino, ".", ino, 2);
        dir_add_entry(st, ino, "..", parent_ino, 2);
    }

    sb_flush(st);

    if (dir_add_entry(st, parent_ino, leaf, ino, S_ISDIR(mode) ? 2 : 1) != 0)
        return -1;

    if (out_ino)
        *out_ino = ino;
    return 0;
}

static int dir_remove_entry(crisp_state_t *st, uint32_t parent_ino, const char *leaf, uint32_t *out_ino)
{
    crisp_inode_t dir;
    if (read_inode(st, parent_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;

    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        uint32_t off = 0;
        while (off < 512U) {
            uint16_t rec_len = 0;
            int vr = dirent_valid(g_sec_buf, off, &rec_len);
            if (vr <= 0)
                break;
            if (dir_rd16(g_sec_buf + off + 2) != 0 && dirent_name_eq(g_sec_buf, off, leaf)) {
                if (out_ino)
                    *out_ino = dir_rd16(g_sec_buf + off + 2);
                dir_wr16(g_sec_buf + off + 2, 0);
                return blk_write(st->dev, pblk, 1, g_sec_buf);
            }
            off += rec_len;
        }
    }
    return -1;
}

static int crispfs_unlink(vfs_mount_t *mnt, const char *rel)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t parent_ino = 0;
    char leaf[VFS_MAX_NAME];
    if (split_parent(st, rel, &parent_ino, leaf) != 0)
        return -1;
    if (kstrcmp(leaf, ".") == 0 || kstrcmp(leaf, "..") == 0)
        return -1;

    uint32_t target_ino = 0;
    if (dir_lookup_in(st, parent_ino, leaf, &target_ino) != 0)
        return -1;
    crisp_inode_t in;
    if (read_inode(st, target_ino, &in) != 0)
        return -1;
    if (S_ISDIR(in.mode))
        return -1;
    if (dir_remove_entry(st, parent_ino, leaf, NULL) != 0)
        return -1;
    crispfs_truncate(mnt, target_ino, 0);
    free_inode(st, target_ino);
    sb_flush(st);
    return 0;
}

static int dir_is_empty(crisp_state_t *st, uint32_t dir_ino)
{
    crisp_inode_t dir;
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return 0;
    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        uint32_t off = 0;
        while (off < 512U) {
            uint16_t rec_len = 0;
            int vr = dirent_valid(g_sec_buf, off, &rec_len);
            if (vr <= 0)
                break;
            if (dir_rd16(g_sec_buf + off + 2) != 0 &&
                !dirent_name_eq(g_sec_buf, off, ".") &&
                !dirent_name_eq(g_sec_buf, off, ".."))
                return 0;
            off += rec_len;
        }
    }
    return 1;
}

static int crispfs_rmdir(vfs_mount_t *mnt, const char *rel)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t parent_ino = 0;
    char leaf[VFS_MAX_NAME];
    if (split_parent(st, rel, &parent_ino, leaf) != 0)
        return -1;
    uint32_t target_ino = 0;
    if (dir_lookup_in(st, parent_ino, leaf, &target_ino) != 0)
        return -1;
    crisp_inode_t in;
    if (read_inode(st, target_ino, &in) != 0 || !S_ISDIR(in.mode))
        return -1;
    if (!dir_is_empty(st, target_ino))
        return -1;
    if (dir_remove_entry(st, parent_ino, leaf, NULL) != 0)
        return -1;
    crispfs_truncate(mnt, target_ino, 0);
    free_inode(st, target_ino);
    sb_flush(st);
    return 0;
}

static int crispfs_rename(vfs_mount_t *mnt, const char *old_rel, const char *new_rel)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t old_parent = 0, new_parent = 0;
    char old_leaf[VFS_MAX_NAME], new_leaf[VFS_MAX_NAME];
    if (split_parent(st, old_rel, &old_parent, old_leaf) != 0)
        return -1;
    if (split_parent(st, new_rel, &new_parent, new_leaf) != 0)
        return -1;

    uint32_t ino = 0;
    if (dir_lookup_in(st, old_parent, old_leaf, &ino) != 0)
        return -1;

    uint32_t existing = 0;
    if (dir_lookup_in(st, new_parent, new_leaf, &existing) == 0) {
        crisp_inode_t ein;
        if (read_inode(st, existing, &ein) != 0)
            return -1;
        if (S_ISDIR(ein.mode)) {
            if (crispfs_rmdir(mnt, new_rel) != 0)
                return -1;
        } else {
            if (crispfs_unlink(mnt, new_rel) != 0)
                return -1;
        }
    }

    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;
    uint8_t type = S_ISDIR(in.mode) ? 2 : (S_ISLNK(in.mode) ? 3 : 1);
    if (dir_add_entry(st, new_parent, new_leaf, ino, type) != 0)
        return -1;
    if (dir_remove_entry(st, old_parent, old_leaf, NULL) != 0)
        return -1;
    sb_flush(st);
    return 0;
}

static int crispfs_chmod(vfs_mount_t *mnt, const char *rel, uint16_t mode)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    uint32_t ino = 0;
    if (resolve_ino(st, rel, &ino) != 0)
        return -1;
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;
    in.mode = (uint16_t)((in.mode & S_IFMT) | (mode & 0777U));
    in.mtime = via_get_seconds();
    return write_inode(st, ino, &in);
}

static int crispfs_symlink(vfs_mount_t *mnt, const char *target, const char *rel)
{
    uint32_t ino = 0;
    if (crispfs_create(mnt, rel, S_IFLNK | 0777U, &ino) != 0)
        return -1;
    uint32_t n = (uint32_t)kstrlen(target);
    if (crispfs_write(mnt, ino, 0, target, n) != (int)n)
        return -1;
    return 0;
}

static int crispfs_readlink(vfs_mount_t *mnt, const char *rel, char *buf, uint32_t cap)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    /* Do not follow the final symlink */
    uint32_t parent_ino = 0;
    char leaf[VFS_MAX_NAME];
    if (split_parent(st, rel, &parent_ino, leaf) != 0)
        return -1;
    uint32_t ino = 0;
    if (dir_lookup_in(st, parent_ino, leaf, &ino) != 0)
        return -1;
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0 || !S_ISLNK(in.mode))
        return -1;
    int n = inode_read_bytes(st, ino, buf, cap);
    return n;
}

static int crispfs_label(vfs_mount_t *mnt, char *out, uint32_t cap)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    if (!st || !out || cap == 0)
        return -1;
    if (st->sb.label[0])
        kstrncpy(out, st->sb.label, cap - 1);
    else if (st->dev)
        kstrncpy(out, st->dev->name, cap - 1);
    out[cap - 1] = '\0';
    return 0;
}

static int crispfs_set_label(vfs_mount_t *mnt, const char *label)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    char old[sizeof(st->sb.label)];
    int rc;

    if (!st || kstrlen(label) >= sizeof(st->sb.label))
        return -1;
    preempt_disable();
    kmemcpy(old, st->sb.label, sizeof(old));
    kmemset(st->sb.label, 0, sizeof(st->sb.label));
    kstrcpy(st->sb.label, label);
    rc = sb_sync(st);
    if (rc != 0)
        kmemcpy(st->sb.label, old, sizeof(old));
    preempt_enable();
    return rc == 0 ? 0 : -1;
}

static int crispfs_format(blk_dev_t *dev, const char *label)
{
    uint8_t sec[512];
    crisp_sb_t sb;
    crisp_inode_t ino;
    uint32_t total, inodes, ibm_blks, bbm_blks, it_blks;
    uint32_t ibm, bbm, itbl, data, b, i;
    uint32_t free_blocks, free_inodes;

    if (!dev || dev->num_sectors < 64)
        return -1;
    crispfs_cache_drop(dev);
    total = dev->num_sectors;
    inodes = total / 8U;
    if (inodes < 32)
        inodes = 32;
    if (inodes > 512)
        inodes = 512;
    ibm = 1;
    ibm_blks = (inodes + 4095U) / 4096U;
    bbm = ibm + ibm_blks;
    bbm_blks = (total + 4095U) / 4096U;
    itbl = bbm + bbm_blks;
    it_blks = (inodes + 7U) / 8U;
    data = itbl + it_blks;
    if (data + 2 >= total)
        return -1;

    kmemset(&sb, 0, sizeof(sb));
    kmemcpy(sb.magic, CRISPFS_MAGIC, 8);
    sb.total_blocks = total;
    sb.inode_count = inodes;
    sb.inode_bitmap_blk = ibm;
    sb.block_bitmap_blk = bbm;
    sb.inode_table_blk = itbl;
    sb.data_start_blk = data;
    free_blocks = total - data;
    free_inodes = inodes - 1U;
    sb.free_blocks = free_blocks;
    sb.free_inodes = free_inodes;
    if (label && label[0])
        kstrncpy(sb.label, label, 31);

    /* A floppy write is a full GCR track rewrite. Clearing every sector
     * would take minutes, and an empty volume only needs its metadata. */
    kmemset(sec, 0, 512);
    if (dev->scsi_id == 0xFF) {
        for (b = 0; b < data; b++) {
            if (blk_write(dev, b, 1, sec) != 0) {
                kprintf("crispfs: floppy format write %u failed\n", b);
                return -1;
            }
        }
    } else {
        for (b = 0; b < total; b++) {
            if (blk_write(dev, b, 1, sec) != 0)
                return -1;
        }
    }

    kmemset(sec, 0, 512);
    kmemcpy(sec, &sb, sizeof(sb));
    if (blk_write(dev, 0, 1, sec) != 0)
        return -1;

    kmemset(sec, 0, 512);
    sec[0] = 0x01; /* inode 1 */
    if (blk_write(dev, ibm, 1, sec) != 0)
        return -1;

    for (i = 0; i < data; i++) {
        uint32_t blk = bbm + (i / 4096U);
        uint32_t bit = i % 4096U;
        if (blk_read(dev, blk, 1, sec) != 0)
            return -1;
        sec[bit / 8U] |= (uint8_t)(1U << (bit % 8U));
        if (blk_write(dev, blk, 1, sec) != 0)
            return -1;
    }

    kmemset(&ino, 0, sizeof(ino));
    ino.mode = S_IFDIR | 0755;
    ino.links = 2;
    ino.size = 0;
    kmemset(sec, 0, 512);
    kmemcpy(sec, &ino, sizeof(ino));
    if (blk_write(dev, itbl, 1, sec) != 0)
        return -1;

    /* Root directory: "." and ".." */
    kmemset(sec, 0, 512);
    dirent_write(sec, 0, 8, 1, 2, ".", 1);
    dirent_write(sec, 8, 8, 1, 2, "..", 2);
    if (blk_write(dev, data, 1, sec) != 0)
        return -1;

    kmemset(&ino, 0, sizeof(ino));
    ino.mode = S_IFDIR | 0755;
    ino.links = 2;
    ino.size = 16;
    ino.direct[0] = data;
    kmemset(sec, 0, 512);
    kmemcpy(sec, &ino, sizeof(ino));
    if (blk_write(dev, itbl, 1, sec) != 0)
        return -1;

    /* mark data block used */
    {
        uint32_t blk = bbm + (data / 4096U);
        uint32_t bit = data % 4096U;
        if (blk_read(dev, blk, 1, sec) != 0)
            return -1;
        sec[bit / 8U] |= (uint8_t)(1U << (bit % 8U));
        if (blk_write(dev, blk, 1, sec) != 0)
            return -1;
    }
    sb.free_blocks = total - data - 1U;
    kmemset(sec, 0, 512);
    kmemcpy(sec, &sb, sizeof(sb));
    return blk_write(dev, 0, 1, sec);
}

static int crispfs_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->fs_name, "crispfs");
    out->total_blocks = st->sb.total_blocks;
    out->free_blocks  = st->sb.free_blocks;
    out->block_size   = 512;
    out->total_inodes = st->sb.inode_count;
    out->free_inodes  = st->sb.free_inodes;
    return 0;
}

static int op_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    int r;
    preempt_disable();
    r = crispfs_mount(mnt, dev);
    preempt_enable();
    return r;
}

static int op_umount(vfs_mount_t *mnt)
{
    int r;
    preempt_disable();
    r = crispfs_umount(mnt);
    preempt_enable();
    return r;
}

static int op_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st_out)
{
    int r;
    preempt_disable();
    r = crispfs_stat(mnt, rel, st_out);
    preempt_enable();
    return r;
}

static int op_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    int r;
    preempt_disable();
    r = crispfs_readdir(mnt, rel, index, out);
    preempt_enable();
    return r;
}

static int op_readdir_batch(vfs_mount_t *mnt, const char *rel, uint32_t start_index,
                            vfs_dirent_t *out, uint32_t max_entries)
{
    int r;
    preempt_disable();
    r = crispfs_readdir_batch(mnt, rel, start_index, out, max_entries);
    preempt_enable();
    return r;
}

static int op_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    int r;
    preempt_disable();
    r = crispfs_read(mnt, ino, offset, buf, len);
    preempt_enable();
    return r;
}

static int op_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    int r;
    preempt_disable();
    r = crispfs_write(mnt, ino, offset, buf, len);
    preempt_enable();
    return r;
}

static int op_create(vfs_mount_t *mnt, const char *rel, uint16_t mode, uint32_t *out_ino)
{
    int r;
    preempt_disable();
    r = crispfs_create(mnt, rel, mode, out_ino);
    preempt_enable();
    return r;
}

static int op_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    int r;
    preempt_disable();
    r = crispfs_truncate(mnt, ino, new_size);
    preempt_enable();
    return r;
}

static int op_unlink(vfs_mount_t *mnt, const char *rel)
{
    int r;
    preempt_disable();
    r = crispfs_unlink(mnt, rel);
    preempt_enable();
    return r;
}

static int op_rename(vfs_mount_t *mnt, const char *old_rel, const char *new_rel)
{
    int r;
    preempt_disable();
    r = crispfs_rename(mnt, old_rel, new_rel);
    preempt_enable();
    return r;
}

static int op_rmdir(vfs_mount_t *mnt, const char *rel)
{
    int r;
    preempt_disable();
    r = crispfs_rmdir(mnt, rel);
    preempt_enable();
    return r;
}

static int op_chmod(vfs_mount_t *mnt, const char *rel, uint16_t mode)
{
    int r;
    preempt_disable();
    r = crispfs_chmod(mnt, rel, mode);
    preempt_enable();
    return r;
}

static int op_symlink(vfs_mount_t *mnt, const char *target, const char *rel)
{
    int r;
    preempt_disable();
    r = crispfs_symlink(mnt, target, rel);
    preempt_enable();
    return r;
}

static int op_readlink(vfs_mount_t *mnt, const char *rel, char *buf, uint32_t cap)
{
    int r;
    preempt_disable();
    r = crispfs_readlink(mnt, rel, buf, cap);
    preempt_enable();
    return r;
}

static int op_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    int r;
    preempt_disable();
    r = crispfs_statfs(mnt, out);
    preempt_enable();
    return r;
}

static int crispfs_sync(vfs_mount_t *mnt)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    if (!st)
        return 0;
    return sb_flush(st);
}

static int op_sync(vfs_mount_t *mnt)
{
    int r;
    preempt_disable();
    r = crispfs_sync(mnt);
    preempt_enable();
    return r;
}

typedef struct crispfs_io_save {
    struct crispfs_io_save *prev;
    uint8_t     sec[512];
    uint8_t     ind[512];
    uint8_t     dind[512];
    uint8_t     tind[512];
    uint8_t     ino[512];
    uint8_t     bm[512];
    blk_dev_t  *ino_dev;
    uint32_t    ino_blk;
    blk_dev_t  *bm_dev;
    uint32_t    bm_blk;
    int         bm_valid;
    int         bm_dirty;
    blk_dev_t  *fresh_dev;
    uint32_t    fresh_blk;
    int         ind_defer;
    blk_dev_t  *ind_dev;
    uint32_t    ind_blk;
    int         ind_dirty;
} crispfs_io_save_t;

static crispfs_io_save_t *g_io_stack;
static int                g_io_depth;

void crispfs_io_enter(void)
{
    crispfs_io_save_t *s = (crispfs_io_save_t *)kmalloc(sizeof(*s));
    if (s) {
        s->prev = g_io_stack;
        kmemcpy(s->sec, g_sec_buf, 512);
        kmemcpy(s->ind, g_ind_buf, 512);
        kmemcpy(s->dind, g_dind_buf, 512);
        kmemcpy(s->tind, g_tind_buf, 512);
        kmemcpy(s->ino, g_ino_buf, 512);
        kmemcpy(s->bm, g_bm_cache, 512);
        s->ino_dev = g_ino_dev;
        s->ino_blk = g_ino_blk;
        s->bm_dev = g_bm_dev;
        s->bm_blk = g_bm_cache_blk;
        s->bm_valid = g_bm_cache_valid;
        s->bm_dirty = g_bm_cache_dirty;
        s->fresh_dev = g_fresh_dev;
        s->fresh_blk = g_fresh_blk;
        s->ind_defer = g_ind_defer;
        s->ind_dev = g_ind_cache_dev;
        s->ind_blk = g_ind_cache_blk;
        s->ind_dirty = g_ind_cache_dirty;
        g_io_stack = s;
    }
    g_io_depth++;
    g_ino_dev = 0;
    g_ino_blk = 0;
    g_bm_cache_valid = 0;
    g_bm_cache_dirty = 0;
    g_bm_dev = 0;
    g_fresh_dev = 0;
    g_fresh_blk = 0;
    g_ind_cache_dev = NULL;
    g_ind_cache_blk = 0;
    g_ind_cache_dirty = 0;
}

void crispfs_io_leave(void)
{
    if (g_io_depth <= 0)
        return;
    bm_cache_flush();
    if (g_ind_cache_dirty && g_ind_cache_dev && g_ind_cache_blk != 0)
        blk_write(g_ind_cache_dev, g_ind_cache_blk, 1, g_ind_buf);
    g_io_depth--;
    if (g_io_stack) {
        crispfs_io_save_t *s = g_io_stack;
        g_io_stack = s->prev;
        kmemcpy(g_sec_buf, s->sec, 512);
        kmemcpy(g_ind_buf, s->ind, 512);
        kmemcpy(g_dind_buf, s->dind, 512);
        kmemcpy(g_tind_buf, s->tind, 512);
        kmemcpy(g_ino_buf, s->ino, 512);
        kmemcpy(g_bm_cache, s->bm, 512);
        g_ino_dev = s->ino_dev;
        g_ino_blk = s->ino_blk;
        g_bm_dev = s->bm_dev;
        g_bm_cache_blk = s->bm_blk;
        g_bm_cache_valid = s->bm_valid;
        g_bm_cache_dirty = s->bm_dirty;
        g_fresh_dev = s->fresh_dev;
        g_fresh_blk = s->fresh_blk;
        g_ind_defer = s->ind_defer;
        g_ind_cache_dev = s->ind_dev;
        g_ind_cache_blk = s->ind_blk;
        g_ind_cache_dirty = s->ind_dirty;
        kfree(s);
    }
}

const fs_ops_t crispfs_ops = {
    .name     = "crispfs",
    .mount    = op_mount,
    .umount   = op_umount,
    .stat          = op_stat,
    .readdir       = op_readdir,
    .readdir_batch = op_readdir_batch,
    .read     = op_read,
    .write    = op_write,
    .create   = op_create,
    .truncate = op_truncate,
    .unlink   = op_unlink,
    .rename   = op_rename,
    .rmdir    = op_rmdir,
    .chmod    = op_chmod,
    .symlink  = op_symlink,
    .readlink = op_readlink,
    .statfs   = op_statfs,
    .sync     = op_sync,
    .format   = crispfs_format,
    .label    = crispfs_label,
    .set_label = crispfs_set_label,
};
