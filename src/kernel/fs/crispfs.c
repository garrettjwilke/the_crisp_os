/*
 * the crisp filesystem (crispfs) — native tiny Unix filesystem for the crisp OS
 *
 * On-disk layout (big-endian 68k native, 512-byte blocks):
 *   Block 0:                  Superblock (magic "CRSPFS01")
 *   inode_bitmap_blk .. :     Inode allocation bitmap (1 bit per inode)
 *   block_bitmap_blk .. :     Data block allocation bitmap (1 bit per block)
 *   inode_table_blk  .. :     Inode array (64 bytes/inode, 8 inodes/block)
 *   data_start_blk   .. :     Data blocks (files & directories)
 *
 * Inode 1 is the root directory '/'.
 * Each inode supports 10 direct blocks (5 KB) + 1 single-indirect block (64 KB)
 * + 1 double-indirect block (8 MB).
 */
#include "crisp.h"
#include "vfs.h"
#include "proc.h"
#include "kstring.h"

#define CRISPFS_MAGIC       "CRSPFS01"
#define CRISPFS_DIRECT      10
#define CRISPFS_INODES_BLK  8   /* 512 / 64 */
#define CRISPFS_DIRENTS_BLK 16  /* 512 / 32 */
#define CRISPFS_PTRS_BLK    128 /* 512 / 4 */

typedef struct {
    char     magic[8];          /* "CRSPFS01" */
    uint32_t total_blocks;
    uint32_t inode_count;
    uint32_t inode_bitmap_blk;
    uint32_t block_bitmap_blk;
    uint32_t inode_table_blk;
    uint32_t data_start_blk;
    uint32_t free_blocks;
    uint32_t free_inodes;
} crisp_sb_t;

typedef struct {
    uint16_t mode;
    uint16_t links;
    uint16_t uid;
    uint16_t gid;
    uint32_t size;
    uint32_t mtime;
    uint32_t direct[CRISPFS_DIRECT];
    uint32_t indirect;
    uint32_t dindirect;
} crisp_inode_t; /* 64 bytes */

typedef struct {
    uint16_t ino;
    uint8_t  type;
    uint8_t  name_len;
    char     name[28];
} crisp_dirent_t; /* 32 bytes */

typedef struct {
    blk_dev_t  *dev;
    crisp_sb_t  sb;
} crisp_state_t;

#define CRISPFS_MAX_MOUNTS  4

static crisp_state_t g_crisp_states[CRISPFS_MAX_MOUNTS];
static bool          g_crisp_used[CRISPFS_MAX_MOUNTS];
static uint8_t       g_sec_buf[512];
static uint8_t       g_dind_buf[512];
static uint8_t       g_dind_leaf_buf[512];
static uint8_t       g_ind_buf[512];
static uint8_t       g_ino_buf[512];
static blk_dev_t    *g_ino_dev;
static uint32_t      g_ino_blk;

static int sb_sync(crisp_state_t *st)
{
    kmemset(g_sec_buf, 0, 512);
    kmemcpy(g_sec_buf, &st->sb, sizeof(st->sb));
    return blk_write(st->dev, 0, 1, g_sec_buf);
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

static uint32_t alloc_bitmap_bit(crisp_state_t *st, uint32_t bm_start, uint32_t max_bits, uint32_t min_bit)
{
    uint32_t bm_blks = (max_bits + 4095U) / 4096U;
    for (uint32_t b = 0; b < bm_blks; b++) {
        if (blk_read(st->dev, bm_start + b, 1, g_sec_buf) != 0)
            return 0;
        for (uint32_t byte = 0; byte < 512; byte++) {
            if (g_sec_buf[byte] == 0xFF)
                continue;
            for (uint32_t bit = 0; bit < 8; bit++) {
                uint32_t idx = b * 4096U + byte * 8U + bit;
                if (idx < min_bit || idx >= max_bits)
                    continue;
                if (!(g_sec_buf[byte] & (1U << bit))) {
                    g_sec_buf[byte] |= (uint8_t)(1U << bit);
                    if (blk_write(st->dev, bm_start + b, 1, g_sec_buf) != 0)
                        return 0;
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
    if (blk_read(st->dev, bm_start + b, 1, g_sec_buf) != 0)
        return;
    g_sec_buf[byte] &= (uint8_t)~(1U << bit);
    blk_write(st->dev, bm_start + b, 1, g_sec_buf);
}

static uint32_t alloc_block(crisp_state_t *st)
{
    uint32_t blk = alloc_bitmap_bit(st, st->sb.block_bitmap_blk,
                                    st->sb.total_blocks, st->sb.data_start_blk);
    if (blk) {
        if (st->sb.free_blocks > 0)
            st->sb.free_blocks--;
        sb_sync(st);
        kmemset(g_sec_buf, 0, 512);
        blk_write(st->dev, blk, 1, g_sec_buf);
    }
    return blk;
}

static void free_block(crisp_state_t *st, uint32_t blk)
{
    if (blk < st->sb.data_start_blk || blk >= st->sb.total_blocks)
        return;
    free_bitmap_bit(st, st->sb.block_bitmap_blk, blk);
    st->sb.free_blocks++;
    sb_sync(st);
}

static uint32_t alloc_inode(crisp_state_t *st)
{
    uint32_t idx = alloc_bitmap_bit(st, st->sb.inode_bitmap_blk,
                                    st->sb.inode_count, 1);
    if (idx == 0)
        return 0;
    if (st->sb.free_inodes > 0)
        st->sb.free_inodes--;
    sb_sync(st);
    return idx + 1U; /* 1-based inode number */
}

static void free_inode(crisp_state_t *st, uint32_t ino)
{
    if (ino <= 1 || ino > st->sb.inode_count)
        return;
    free_bitmap_bit(st, st->sb.inode_bitmap_blk, ino - 1U);
    st->sb.free_inodes++;
    sb_sync(st);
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

        if (blk_read(st->dev, in->indirect, 1, g_ind_buf) != 0)
            return 0;
        uint32_t *ptrs = (uint32_t *)g_ind_buf;
        if (ptrs[lblk] == 0 && allocate) {
            uint32_t nb = alloc_block(st);
            if (nb == 0)
                return 0;
            if (blk_read(st->dev, in->indirect, 1, g_ind_buf) != 0)
                return 0;
            ptrs = (uint32_t *)g_ind_buf;
            ptrs[lblk] = nb;
            blk_write(st->dev, in->indirect, 1, g_ind_buf);
        }
        return ptrs[lblk];
    }

    lblk -= CRISPFS_PTRS_BLK;
    if (lblk >= (uint32_t)(CRISPFS_PTRS_BLK * CRISPFS_PTRS_BLK))
        return 0;

    {
        uint32_t i1 = lblk / CRISPFS_PTRS_BLK;
        uint32_t i2 = lblk % CRISPFS_PTRS_BLK;
        uint32_t *l1, *l2;
        uint32_t child;

        if (in->dindirect == 0) {
            if (!allocate)
                return 0;
            in->dindirect = alloc_block(st);
            if (in->dindirect == 0)
                return 0;
        }
        if (blk_read(st->dev, in->dindirect, 1, g_dind_buf) != 0)
            return 0;
        l1 = (uint32_t *)g_dind_buf;
        if (l1[i1] == 0) {
            if (!allocate)
                return 0;
            child = alloc_block(st);
            if (child == 0)
                return 0;
            if (blk_read(st->dev, in->dindirect, 1, g_dind_buf) != 0)
                return 0;
            l1 = (uint32_t *)g_dind_buf;
            l1[i1] = child;
            blk_write(st->dev, in->dindirect, 1, g_dind_buf);
        } else {
            child = l1[i1];
        }
        if (blk_read(st->dev, child, 1, g_dind_leaf_buf) != 0)
            return 0;
        l2 = (uint32_t *)g_dind_leaf_buf;
        if (l2[i2] == 0 && allocate) {
            uint32_t nb = alloc_block(st);
            if (nb == 0)
                return 0;
            if (blk_read(st->dev, child, 1, g_dind_leaf_buf) != 0)
                return 0;
            l2 = (uint32_t *)g_dind_leaf_buf;
            l2[i2] = nb;
            blk_write(st->dev, child, 1, g_dind_leaf_buf);
        }
        return l2[i2];
    }
}

static int dir_lookup_in(crisp_state_t *st, uint32_t dir_ino, const char *name, uint32_t *out_ino)
{
    crisp_inode_t dir;
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;

    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b < nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, false);
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        crisp_dirent_t *ents = (crisp_dirent_t *)g_sec_buf;
        for (int i = 0; i < CRISPFS_DIRENTS_BLK; i++) {
            if (ents[i].ino == 0)
                continue;
            if (kstrcmp(ents[i].name, name) == 0) {
                *out_ino = ents[i].ino;
                return 0;
            }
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

static int resolve_ino_depth(crisp_state_t *st, const char *rel, uint32_t *out_ino, int depth)
{
    uint32_t cur = 1; /* root inode */
    const char *p = rel;
    while (*p == '/')
        p++;

    while (*p) {
        char comp[VFS_MAX_NAME];
        size_t len = 0;
        while (*p && *p != '/' && len < VFS_MAX_NAME - 1)
            comp[len++] = *p++;
        comp[len] = '\0';
        while (*p && *p != '/')
            p++;
        while (*p == '/')
            p++;

        uint32_t next = 0;
        if (dir_lookup_in(st, cur, comp, &next) != 0)
            return -1;

        crisp_inode_t in;
        if (read_inode(st, next, &in) != 0)
            return -1;
        if (S_ISLNK(in.mode) && depth < 8) {
            char target[VFS_MAX_PATH];
            int n = inode_read_bytes(st, next, target, sizeof(target) - 1);
            if (n < 0)
                return -1;
            target[n] = '\0';
            char joined[VFS_MAX_PATH * 2];
            if (target[0] == '/') {
                kstrncpy(joined, target, sizeof(joined) - 1);
            } else {
                /* Follow relative to current directory path prefix */
                kstrncpy(joined, target, sizeof(joined) - 1);
            }
            joined[sizeof(joined) - 1] = '\0';
            if (*p) {
                size_t jl = kstrlen(joined);
                if (jl + 1 + kstrlen(p) < sizeof(joined)) {
                    joined[jl] = '/';
                    kstrcpy(joined + jl + 1, p);
                }
            }
            return resolve_ino_depth(st, joined, out_ino, depth + 1);
        }
        cur = next;
    }

    *out_ino = cur;
    return 0;
}

static int resolve_ino(crisp_state_t *st, const char *rel, uint32_t *out_ino)
{
    return resolve_ino_depth(st, rel, out_ino, 0);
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
    if (read_inode(st, dir_ino, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;

    uint32_t nblks = (dir.size + 511U) / 512U;
    for (uint32_t b = 0; b <= nblks; b++) {
        uint32_t pblk = inode_get_block(st, &dir, b, true);
        if (!pblk)
            return -1;
        if (b == nblks) {
            dir.size = (b + 1U) * 512U;
            write_inode(st, dir_ino, &dir);
        }
        if (blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            return -1;
        crisp_dirent_t *ents = (crisp_dirent_t *)g_sec_buf;
        for (int i = 0; i < CRISPFS_DIRENTS_BLK; i++) {
            if (ents[i].ino == 0) {
                ents[i].ino = (uint16_t)child_ino;
                ents[i].type = type;
                ents[i].name_len = (uint8_t)kstrlen(name);
                kmemset(ents[i].name, 0, sizeof(ents[i].name));
                kstrncpy(ents[i].name, name, sizeof(ents[i].name) - 1);
                return blk_write(st->dev, pblk, 1, g_sec_buf);
            }
        }
    }
    return -1;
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
    mnt->fs_data = &g_crisp_states[slot];
    return 0;
}

static int crispfs_umount(vfs_mount_t *mnt)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    if (!st)
        return 0;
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
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        crisp_dirent_t *ents = (crisp_dirent_t *)g_sec_buf;
        for (int i = 0; i < CRISPFS_DIRENTS_BLK; i++) {
            if (ents[i].ino == 0)
                continue;
            if (seen == index) {
                uint32_t child_ino = ents[i].ino;
                kstrncpy(out->name, ents[i].name, VFS_MAX_NAME - 1);
                out->name[VFS_MAX_NAME - 1] = '\0';
                out->ino = child_ino;
                crisp_inode_t child;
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
        crisp_dirent_t *ents;
        if (!pblk || blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
            continue;
        ents = (crisp_dirent_t *)g_sec_buf;
        for (int i = 0; i < CRISPFS_DIRENTS_BLK && got < max_count; i++) {
            if (ents[i].ino == 0)
                continue;
            if (seen >= start_index) {
                vfs_dirent_t *dst = &out[got++];
                crisp_inode_t child;
                kstrncpy(dst->name, ents[i].name, VFS_MAX_NAME - 1);
                dst->name[VFS_MAX_NAME - 1] = '\0';
                dst->ino = ents[i].ino;
                if (read_inode(st, ents[i].ino, &child) == 0) {
                    dst->mode = child.mode;
                    dst->size = child.size;
                    dst->mtime = child.mtime;
                } else {
                    dst->mode = (ents[i].type == 2) ? (S_IFDIR | 0755U) : (S_IFREG | 0644U);
                    dst->size = 0;
                    dst->mtime = 0;
                }
            }
            seen++;
        }
    }
    return (int)got;
}

static uint32_t inode_lookup_block_cached(crisp_state_t *st, const crisp_inode_t *in,
                                          uint32_t lblk, bool *ind_loaded)
{
    if (lblk < CRISPFS_DIRECT)
        return in->direct[lblk];
    lblk -= CRISPFS_DIRECT;
    if (lblk < CRISPFS_PTRS_BLK) {
        if (in->indirect == 0)
            return 0;
        if (!*ind_loaded) {
            if (blk_read(st->dev, in->indirect, 1, g_ind_buf) != 0)
                return 0;
            *ind_loaded = true;
        }
        return ((const uint32_t *)g_ind_buf)[lblk];
    }
    lblk -= CRISPFS_PTRS_BLK;
    if (lblk >= (uint32_t)(CRISPFS_PTRS_BLK * CRISPFS_PTRS_BLK) || in->dindirect == 0)
        return 0;
    {
        uint32_t i1 = lblk / CRISPFS_PTRS_BLK;
        uint32_t i2 = lblk % CRISPFS_PTRS_BLK;
        uint32_t child;
        if (blk_read(st->dev, in->dindirect, 1, g_dind_buf) != 0)
            return 0;
        child = ((const uint32_t *)g_dind_buf)[i1];
        if (child == 0)
            return 0;
        if (blk_read(st->dev, child, 1, g_dind_leaf_buf) != 0)
            return 0;
        return ((const uint32_t *)g_dind_leaf_buf)[i2];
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

    while (done < len) {
        uint32_t pos = offset + done;
        uint32_t lblk = pos >> 9;
        uint32_t boff = pos & 511U;
        uint32_t rem = len - done;

        /* Fast path: coalesce contiguous full-sector reads directly into dst */
        if (boff == 0 && rem >= 512U) {
            uint32_t first_pblk = inode_lookup_block_cached(st, &in, lblk, &ind_loaded);
            if (first_pblk != 0) {
                uint32_t max_run = rem >> 9;
                if (max_run > 32U)
                    max_run = 32U;
                uint32_t run = 1U;
                while (run < max_run) {
                    uint32_t next_pblk = inode_lookup_block_cached(st, &in, lblk + run, &ind_loaded);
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

        uint32_t pblk = inode_lookup_block_cached(st, &in, lblk, &ind_loaded);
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
    while (done < len) {
        uint32_t pos = offset + done;
        uint32_t lblk = pos >> 9;
        uint32_t boff = pos & 511U;
        uint32_t chunk = 512U - boff;
        if (chunk > len - done)
            chunk = len - done;

        uint32_t pblk = inode_get_block(st, &in, lblk, true);
        if (pblk == 0)
            break;

        if (boff != 0 || chunk != 512U) {
            if (blk_read(st->dev, pblk, 1, g_sec_buf) != 0)
                break;
        }
        kmemcpy(g_sec_buf + boff, src + done, chunk);
        if (blk_write(st->dev, pblk, 1, g_sec_buf) != 0)
            break;
        done += chunk;
    }

    if (offset + done > in.size)
        in.size = offset + done;
    in.mtime = via_get_seconds();
    write_inode(st, ino, &in);
    return (int)done;
}

static int crispfs_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    crisp_state_t *st = (crisp_state_t *)mnt->fs_data;
    crisp_inode_t in;
    if (read_inode(st, ino, &in) != 0)
        return -1;

    if (new_size == 0) {
        for (int i = 0; i < CRISPFS_DIRECT; i++) {
            if (in.direct[i]) {
                free_block(st, in.direct[i]);
                in.direct[i] = 0;
            }
        }
        if (in.indirect) {
            if (blk_read(st->dev, in.indirect, 1, g_ind_buf) == 0) {
                uint32_t *ptrs = (uint32_t *)g_ind_buf;
                for (int i = 0; i < CRISPFS_PTRS_BLK; i++) {
                    if (ptrs[i])
                        free_block(st, ptrs[i]);
                }
            }
            free_block(st, in.indirect);
            in.indirect = 0;
        }
        if (in.dindirect) {
            if (blk_read(st->dev, in.dindirect, 1, g_dind_buf) == 0) {
                uint32_t *l1 = (uint32_t *)g_dind_buf;
                for (int i = 0; i < CRISPFS_PTRS_BLK; i++) {
                    if (!l1[i])
                        continue;
                    if (blk_read(st->dev, l1[i], 1, g_dind_leaf_buf) == 0) {
                        uint32_t *l2 = (uint32_t *)g_dind_leaf_buf;
                        for (int j = 0; j < CRISPFS_PTRS_BLK; j++) {
                            if (l2[j])
                                free_block(st, l2[j]);
                        }
                    }
                    free_block(st, l1[i]);
                }
            }
            free_block(st, in.dindirect);
            in.dindirect = 0;
        }
    }
    in.size = new_size;
    in.mtime = via_get_seconds();
    return write_inode(st, ino, &in);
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
        crisp_dirent_t *ents = (crisp_dirent_t *)g_sec_buf;
        for (int i = 0; i < CRISPFS_DIRENTS_BLK; i++) {
            if (ents[i].ino != 0 && kstrcmp(ents[i].name, leaf) == 0) {
                if (out_ino)
                    *out_ino = ents[i].ino;
                ents[i].ino = 0;
                return blk_write(st->dev, pblk, 1, g_sec_buf);
            }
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
        crisp_dirent_t *ents = (crisp_dirent_t *)g_sec_buf;
        for (int i = 0; i < CRISPFS_DIRENTS_BLK; i++) {
            if (ents[i].ino == 0)
                continue;
            if (kstrcmp(ents[i].name, ".") == 0 || kstrcmp(ents[i].name, "..") == 0)
                continue;
            return 0;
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
};
