/*
 * the crisp kernel — HFS (Macintosh Hierarchical File System) driver
 *
 * Read/write/format for 800K and other HFS volumes. Catalog B-tree plus
 * data-fork extents. Resource forks are ignored for listing and copies.
 */
#include "crisp.h"
#include "vfs.h"
#include "kstring.h"
#include "kalloc.h"
#include "floppy.h"
#include "blk.h"

#define HFS_SIG        0x4244
#define HFS_MAX_MOUNTS 8
#define HFS_ICACHE     32
#define HFS_ROOT_CNID  2

typedef struct {
    uint16_t start;
    uint16_t count;
} hfs_ext_t;

typedef struct {
    blk_dev_t *dev;
    uint16_t   al_bl_st;
    uint16_t   al_blk_siz; /* bytes */
    uint16_t   nm_al_blks;
    uint16_t   vbm_st;
    uint32_t   cat_start;  /* allocation block */
    uint32_t   cat_count;
    uint32_t   xt_start;
    uint32_t   xt_count;
    char       label[28];
} hfs_state_t;

typedef struct {
    bool     used;
    uint32_t cnid;
    uint32_t parent;
    uint32_t size;
    uint16_t mode;
    uint32_t mtime;
    hfs_ext_t ext[3];
    char     name[32];
} hfs_icache_t;

static hfs_state_t  g_hfs[HFS_MAX_MOUNTS];
static bool         g_hfs_used[HFS_MAX_MOUNTS];
static hfs_icache_t g_hic[HFS_ICACHE];
static uint8_t      g_hsec[512];
static uint32_t     g_hfs_next_cnid = 16;

static void hic_clear(void)
{
    kmemset(g_hic, 0, sizeof(g_hic));
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t hfs_lba(const hfs_state_t *h, uint32_t alblk, uint32_t off)
{
    uint32_t spb = h->al_blk_siz / 512U;
    return (uint32_t)h->al_bl_st + alblk * spb + off;
}

static int hfs_read_al(hfs_state_t *h, uint32_t alblk, uint32_t sec_in, uint8_t *buf)
{
    return blk_read(h->dev, hfs_lba(h, alblk, sec_in), 1, buf);
}

static int hfs_write_al(hfs_state_t *h, uint32_t alblk, uint32_t sec_in, const uint8_t *buf)
{
    return blk_write(h->dev, hfs_lba(h, alblk, sec_in), 1, buf);
}

static hfs_icache_t *hic_get(uint32_t cnid)
{
    int i;
    for (i = 0; i < HFS_ICACHE; i++) {
        if (g_hic[i].used && g_hic[i].cnid == cnid)
            return &g_hic[i];
    }
    return NULL;
}

static hfs_icache_t *hic_put(uint32_t cnid, uint32_t parent, uint16_t mode,
                             uint32_t size, uint32_t mtime, const hfs_ext_t *ext,
                             const char *name)
{
    int i, slot = 0;
    for (i = 0; i < HFS_ICACHE; i++) {
        if (g_hic[i].used && g_hic[i].cnid == cnid)
            return &g_hic[i];
    }
    for (i = 0; i < HFS_ICACHE; i++) {
        if (!g_hic[i].used) {
            slot = i;
            break;
        }
        slot = i;
    }
    kmemset(&g_hic[slot], 0, sizeof(g_hic[slot]));
    g_hic[slot].used = true;
    g_hic[slot].cnid = cnid;
    g_hic[slot].parent = parent;
    g_hic[slot].mode = mode;
    g_hic[slot].size = size;
    g_hic[slot].mtime = mtime;
    if (ext)
        kmemcpy(g_hic[slot].ext, ext, sizeof(g_hic[slot].ext));
    if (name)
        kstrncpy(g_hic[slot].name, name, 31);
    return &g_hic[slot];
}

static int hfs_cat_read_node(hfs_state_t *h, uint32_t node, uint8_t *buf)
{
    uint32_t spb = h->al_blk_siz / 512U;
    uint32_t sec = node; /* 512-byte nodes */
    uint32_t al = h->cat_start + (sec / spb);
    uint32_t off = sec % spb;
    if (node >= h->cat_count * spb)
        return -1;
    return hfs_read_al(h, al, off, buf);
}

static int hfs_walk_catalog(hfs_state_t *h,
                            int (*cb)(hfs_state_t *, uint32_t, uint32_t,
                                      const uint8_t *, const uint8_t *, void *),
                            void *arg)
{
    uint8_t node[512];
    uint32_t n, first, last, recs, i;
    uint16_t depth;

    if (hfs_cat_read_node(h, 0, node) != 0)
        return -1;
    depth = be16(node + 14);
    first = be32(node + 24);
    last = be32(node + 28);
    (void)depth;
    if (first == 0)
        first = be32(node + 16); /* root if no leaves listed */
    n = first;
    while (n) {
        if (hfs_cat_read_node(h, n, node) != 0)
            return -1;
        recs = be16(node + 10);
        for (i = 0; i < recs; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint8_t klen;
            uint32_t parent;
            const uint8_t *key, *rec;
            if (off < 14 || off >= 500)
                continue;
            key = node + off;
            klen = key[0];
            if (klen < 6)
                continue;
            parent = be32(key + 2);
            rec = key + 1 + klen;
            if (((1 + klen) & 1) != 0)
                rec++;
            if (cb(h, parent, i, key, rec, arg) != 0)
                return 0;
        }
        if (n == last)
            break;
        n = be32(node + 0); /* fLink */
        if (n == 0)
            break;
    }
    return 0;
}

typedef struct {
    uint32_t parent;
    uint32_t want_index;
    uint32_t seen;
    int      found;
    uint32_t cnid;
    uint16_t mode;
    uint32_t size;
    uint32_t mtime;
    hfs_ext_t ext[3];
    char     name[32];
    const char *want_name;
} hfs_find_t;

static void hfs_copy_name(char *out, const uint8_t *key)
{
    uint8_t nlen = key[6];
    if (nlen > 31)
        nlen = 31;
    kmemcpy(out, key + 7, nlen);
    out[nlen] = '\0';
}

static int hfs_find_cb(hfs_state_t *h, uint32_t parent, uint32_t idx,
                       const uint8_t *key, const uint8_t *rec, void *arg)
{
    hfs_find_t *f = (hfs_find_t *)arg;
    uint8_t typ = rec[0];
    (void)h;
    (void)idx;
    if (parent != f->parent)
        return 0;
    if (typ != 1 && typ != 2)
        return 0;
    if (key[6] == 0)
        return 0;
    if (f->want_name) {
        char nm[32];
        hfs_copy_name(nm, key);
        if (kstrcmp(nm, f->want_name) != 0)
            return 0;
    } else if (f->seen++ != f->want_index) {
        return 0;
    }
    f->found = 1;
    hfs_copy_name(f->name, key);
    if (typ == 1) {
        f->mode = S_IFDIR | 0755;
        f->cnid = be32(rec + 6);
        f->size = 0;
        f->mtime = be32(rec + 16);
    } else {
        f->mode = S_IFREG | 0644;
        f->cnid = be32(rec + 20);
        f->size = be32(rec + 26);
        f->mtime = be32(rec + 44);
        f->ext[0].start = be16(rec + 74);
        f->ext[0].count = be16(rec + 76);
        f->ext[1].start = be16(rec + 78);
        f->ext[1].count = be16(rec + 80);
        f->ext[2].start = be16(rec + 82);
        f->ext[2].count = be16(rec + 84);
    }
    return 1;
}

static int hfs_lookup(hfs_state_t *h, uint32_t parent, const char *name, hfs_find_t *out)
{
    kmemset(out, 0, sizeof(*out));
    out->parent = parent;
    out->want_name = name;
    hfs_walk_catalog(h, hfs_find_cb, out);
    return out->found ? 0 : -1;
}

static int hfs_resolve(hfs_state_t *h, const char *rel, hfs_find_t *out)
{
    char copy[VFS_MAX_PATH];
    char *p, *slash;
    uint32_t parent = HFS_ROOT_CNID;
    hfs_find_t cur;

    if (!rel || rel[0] == '\0' || (rel[0] == '/' && rel[1] == '\0')) {
        kmemset(out, 0, sizeof(*out));
        out->cnid = HFS_ROOT_CNID;
        out->mode = S_IFDIR | 0755;
        out->parent = 1;
        kstrcpy(out->name, h->label);
        hic_put(HFS_ROOT_CNID, 1, out->mode, 0, 0, NULL, h->label);
        return 0;
    }
    kstrncpy(copy, rel[0] == '/' ? rel + 1 : rel, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    p = copy;
    kmemset(&cur, 0, sizeof(cur));
    cur.cnid = HFS_ROOT_CNID;
    cur.mode = S_IFDIR | 0755;
    while (*p) {
        slash = kstrchr(p, '/');
        if (slash)
            *slash = '\0';
        if (p[0] && kstrcmp(p, ".") != 0) {
            if (hfs_lookup(h, cur.cnid, p, &cur) != 0) {
                /* Older volumes created here stored root children under CNID 1. */
                if (parent != HFS_ROOT_CNID || hfs_lookup(h, 1, p, &cur) != 0)
                    return -1;
            }
            hic_put(cur.cnid, parent, cur.mode, cur.size, cur.mtime, cur.ext, cur.name);
        }
        parent = cur.cnid;
        if (!slash)
            break;
        p = slash + 1;
    }
    *out = cur;
    return 0;
}

static int hfs_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    int slot = -1, i;
    hfs_state_t *h;
    uint8_t nlen;

    if (!dev || blk_read(dev, 2, 1, g_hsec) != 0)
        return -1;
    if (be16(g_hsec) != HFS_SIG)
        return -1;
    for (i = 0; i < HFS_MAX_MOUNTS; i++) {
        if (!g_hfs_used[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    hic_clear();
    h = &g_hfs[slot];
    kmemset(h, 0, sizeof(*h));
    h->dev = dev;
    h->nm_al_blks = be16(g_hsec + 18);
    h->al_blk_siz = (uint16_t)be32(g_hsec + 20);
    h->al_bl_st = be16(g_hsec + 28);
    h->vbm_st = be16(g_hsec + 14);
    if (h->al_blk_siz < 512 || (h->al_blk_siz & 511U))
        return -1;
    h->xt_count = be32(g_hsec + 130) / h->al_blk_siz;
    h->xt_start = be16(g_hsec + 134);
    h->cat_count = be32(g_hsec + 146) / h->al_blk_siz;
    h->cat_start = be16(g_hsec + 150);
    if (be32(g_hsec + 30) >= 16U)
        g_hfs_next_cnid = be32(g_hsec + 30);
    nlen = g_hsec[36];
    if (nlen > 27)
        nlen = 27;
    kmemcpy(h->label, g_hsec + 37, nlen);
    h->label[nlen] = '\0';
    g_hfs_used[slot] = true;
    mnt->fs_data = h;
    return 0;
}

static int hfs_cat_update_file(hfs_state_t *h, hfs_icache_t *ic);

static int hfs_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st)
{
    hfs_find_t f;
    if (hfs_resolve((hfs_state_t *)mnt->fs_data, rel, &f) != 0)
        return -1;
    st->ino = f.cnid;
    st->mode = f.mode;
    st->links = 1;
    st->size = f.size;
    st->mtime = f.mtime;
    return 0;
}

static int hfs_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    hfs_find_t dir, f;
    if (hfs_resolve(h, rel, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;
    kmemset(&f, 0, sizeof(f));
    f.parent = dir.cnid;
    f.want_index = index;
    hfs_walk_catalog(h, hfs_find_cb, &f);
    if (!f.found)
        return -1;
    out->ino = f.cnid;
    out->mode = f.mode;
    out->size = f.size;
    out->mtime = f.mtime;
    kstrncpy(out->name, f.name, VFS_MAX_NAME - 1);
    hic_put(f.cnid, dir.cnid, f.mode, f.size, f.mtime, f.ext, f.name);
    return 0;
}

static int hfs_map_byte(hfs_state_t *h, hfs_icache_t *ic, uint32_t off,
                        uint32_t *lba, uint32_t *sec_off)
{
    uint32_t skip = off / h->al_blk_siz;
    uint32_t i, seen = 0;
    for (i = 0; i < 3; i++) {
        if (skip < seen + ic->ext[i].count) {
            uint32_t al = ic->ext[i].start + (skip - seen);
            *lba = hfs_lba(h, al, (off % h->al_blk_siz) / 512U);
            *sec_off = off & 511U;
            return 0;
        }
        seen += ic->ext[i].count;
    }
    return -1;
}

static int hfs_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    hfs_icache_t *ic = hic_get(ino);
    uint8_t *dst = (uint8_t *)buf;
    uint32_t done = 0;

    if (!ic || S_ISDIR(ic->mode))
        return -1;
    if (offset >= ic->size)
        return 0;
    if (offset + len > ic->size)
        len = ic->size - offset;
    while (done < len) {
        uint32_t lba, soff, chunk;
        if (hfs_map_byte(h, ic, offset + done, &lba, &soff) != 0)
            break;
        if (blk_read(h->dev, lba, 1, g_hsec) != 0)
            return -1;
        chunk = 512U - soff;
        if (chunk > len - done)
            chunk = len - done;
        kmemcpy(dst + done, g_hsec + soff, chunk);
        done += chunk;
    }
    return (int)done;
}

static int hfs_bm_alloc(hfs_state_t *h, uint16_t *out)
{
    uint32_t i;
    uint8_t bm[512];
    if (blk_read(h->dev, h->vbm_st, 1, bm) != 0)
        return -1;
    for (i = 0; i < h->nm_al_blks && i < 4096; i++) {
        if ((bm[i / 8] & (uint8_t)(0x80 >> (i % 8))) == 0) {
            bm[i / 8] |= (uint8_t)(0x80 >> (i % 8));
            if (blk_write(h->dev, h->vbm_st, 1, bm) != 0)
                return -1;
            *out = (uint16_t)i;
            return 0;
        }
    }
    return -1;
}

static int hfs_extend(hfs_state_t *h, hfs_icache_t *ic)
{
    uint16_t al;
    int i;

    if (hfs_bm_alloc(h, &al) != 0)
        return -1;
    if (ic->ext[0].count == 0) {
        ic->ext[0].start = al;
        ic->ext[0].count = 1;
        return 0;
    }
    for (i = 0; i < 3; i++) {
        if (ic->ext[i].count == 0)
            continue;
        if ((uint16_t)(ic->ext[i].start + ic->ext[i].count) == al) {
            ic->ext[i].count++;
            return 0;
        }
    }
    for (i = 0; i < 3; i++) {
        if (ic->ext[i].count == 0) {
            ic->ext[i].start = al;
            ic->ext[i].count = 1;
            return 0;
        }
    }
    return -1;
}

static int hfs_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    hfs_icache_t *ic = hic_get(ino);
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t done = 0;

    if (!ic || S_ISDIR(ic->mode))
        return -1;
    while (done < len) {
        uint32_t lba, soff, chunk;
        if (hfs_map_byte(h, ic, offset + done, &lba, &soff) != 0) {
            if (hfs_extend(h, ic) != 0)
                return done ? (int)done : -1;
            continue;
        }
        if (blk_read(h->dev, lba, 1, g_hsec) != 0)
            return -1;
        chunk = 512U - soff;
        if (chunk > len - done)
            chunk = len - done;
        kmemcpy(g_hsec + soff, src + done, chunk);
        if (blk_write(h->dev, lba, 1, g_hsec) != 0)
            return -1;
        done += chunk;
    }
    if (offset + done > ic->size)
        ic->size = offset + done;
    return (int)done;
}

static int hfs_flush_dev(hfs_state_t *h)
{
    if (h && h->dev && h->dev->scsi_id == 0xFF)
        return floppy_sync();
    return 0;
}

static int hfs_sync(vfs_mount_t *mnt)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    uint8_t mdb[512];
    int i;

    if (!h)
        return -1;
    for (i = 0; i < HFS_ICACHE; i++) {
        if (g_hic[i].used && !S_ISDIR(g_hic[i].mode))
            hfs_cat_update_file(h, &g_hic[i]);
    }
    if (floppy_index(h->dev) >= 0 && floppy_write_protected(floppy_index(h->dev)))
        return 0;
    if (blk_read(h->dev, 2, 1, mdb) == 0 && be16(mdb) == HFS_SIG) {
        if (floppy_index(h->dev) >= 0 && be32(mdb + 30) == g_hfs_next_cnid)
            return hfs_flush_dev(h);
        put_be32(mdb + 30, g_hfs_next_cnid);
        if (blk_write(h->dev, 2, 1, mdb) != 0)
            return -1;
        if (h->dev->num_sectors >= 2U &&
            blk_write(h->dev, h->dev->num_sectors - 2U, 1, mdb) != 0)
            return -1;
    }
    return hfs_flush_dev(h);
}

static int hfs_umount(vfs_mount_t *mnt)
{
    int i;

    hfs_sync(mnt);
    hic_clear();
    for (i = 0; i < HFS_MAX_MOUNTS; i++) {
        if (g_hfs_used[i] && mnt->fs_data == &g_hfs[i]) {
            g_hfs_used[i] = false;
            return 0;
        }
    }
    return 0;
}

static int hfs_cat_append(hfs_state_t *h, uint32_t parent, const char *name,
                          uint8_t typ, uint32_t cnid, uint16_t al_start)
{
    uint8_t node[512];
    uint8_t key[40];
    uint8_t rec[102];
    uint8_t nlen = (uint8_t)kstrlen(name);
    uint16_t ksz, rsz, recs, free_off, need;
    uint32_t leaf = 1;

    if (nlen == 0 || nlen > 31)
        return -1;
    if (hfs_cat_read_node(h, 0, node) != 0)
        return -1;
    leaf = be32(node + 28);
    if (leaf == 0)
        leaf = 1;
    if (hfs_cat_read_node(h, leaf, node) != 0)
        return -1;
    recs = be16(node + 10);
    free_off = be16(node + 512 - 2 * (recs + 1));
    kmemset(key, 0, sizeof(key));
    key[0] = (uint8_t)(6 + nlen);
    put_be32(key + 2, parent);
    key[6] = nlen;
    kmemcpy(key + 7, name, nlen);
    ksz = (uint16_t)(1 + key[0]);
    if (ksz & 1)
        ksz++;
    kmemset(rec, 0, sizeof(rec));
    rec[0] = typ;
    if (typ == 1) {
        put_be32(rec + 6, cnid);
        rsz = 70;
    } else {
        put_be32(rec + 20, cnid);
        put_be16(rec + 74, al_start);
        put_be16(rec + 76, al_start ? 1 : 0);
        rsz = 102;
    }
    need = (uint16_t)(ksz + rsz + 2);
    if ((uint32_t)free_off + need + 2U * (recs + 2) >= 512U)
        return -1;
    kmemcpy(node + free_off, key, ksz);
    kmemcpy(node + free_off + ksz, rec, rsz);
    recs++;
    put_be16(node + 10, recs);
    /* Keep existing record offsets. The new record is last; free space
     * follows it. Shifting the table used to clobber record 0. */
    put_be16(node + 512 - 2 * recs, free_off);
    put_be16(node + 512 - 2 * (recs + 1), (uint16_t)(free_off + ksz + rsz));
    {
        uint32_t spb = h->al_blk_siz / 512U;
        uint32_t al = h->cat_start + (leaf / spb);
        uint32_t off = leaf % spb;
        if (hfs_write_al(h, al, off, node) != 0)
            return -1;
    }
    return 0;
}

static int hfs_cat_append_thread(hfs_state_t *h, uint32_t cnid, uint32_t parent,
                                 const char *name)
{
    uint8_t node[512];
    uint8_t key[8];
    uint8_t rec[46];
    uint8_t nlen = (uint8_t)kstrlen(name);
    uint16_t recs, free_off, need;
    uint32_t leaf = 1;

    if (nlen == 0 || nlen > 31)
        return -1;
    if (hfs_cat_read_node(h, 0, node) != 0)
        return -1;
    leaf = be32(node + 28);
    if (leaf == 0)
        leaf = 1;
    if (hfs_cat_read_node(h, leaf, node) != 0)
        return -1;
    recs = be16(node + 10);
    free_off = be16(node + 512 - 2 * (recs + 1));
    kmemset(key, 0, sizeof(key));
    key[0] = 6;
    put_be32(key + 2, cnid);
    kmemset(rec, 0, sizeof(rec));
    rec[0] = 3;
    put_be32(rec + 10, parent);
    rec[14] = nlen;
    kmemcpy(rec + 15, name, nlen);
    need = (uint16_t)(8 + 46 + 2);
    if ((uint32_t)free_off + need + 2U * (recs + 2) >= 512U)
        return -1;
    kmemcpy(node + free_off, key, 8);
    kmemcpy(node + free_off + 8, rec, 46);
    recs++;
    put_be16(node + 10, recs);
    put_be16(node + 512 - 2 * recs, free_off);
    put_be16(node + 512 - 2 * (recs + 1), (uint16_t)(free_off + 8 + 46));
    {
        uint32_t spb = h->al_blk_siz / 512U;
        uint32_t al = h->cat_start + (leaf / spb);
        uint32_t off = leaf % spb;
        if (hfs_write_al(h, al, off, node) != 0)
            return -1;
    }
    return 0;
}

static int hfs_cat_update_file(hfs_state_t *h, hfs_icache_t *ic)
{
    uint8_t node[512];
    uint32_t n, first, last, recs, i;
    uint32_t py;

    if (!h || !ic)
        return -1;
    if (hfs_cat_read_node(h, 0, node) != 0)
        return -1;
    first = be32(node + 24);
    last = be32(node + 28);
    n = first ? first : 1;
    py = ic->size;
    if (h->al_blk_siz)
        py = ((ic->size + h->al_blk_siz - 1U) / h->al_blk_siz) * h->al_blk_siz;
    while (n) {
        if (hfs_cat_read_node(h, n, node) != 0)
            return -1;
        recs = be16(node + 10);
        for (i = 0; i < recs; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint8_t *key, *rec;
            uint8_t klen;
            if (off < 14 || off >= 500)
                continue;
            key = node + off;
            klen = key[0];
            rec = key + 1 + klen;
            if (((1 + klen) & 1) != 0)
                rec++;
            if (rec[0] != 2 || be32(rec + 20) != ic->cnid)
                continue;
            put_be32(rec + 26, ic->size);
            put_be32(rec + 30, py);
            put_be16(rec + 74, ic->ext[0].start);
            put_be16(rec + 76, ic->ext[0].count);
            put_be16(rec + 78, ic->ext[1].start);
            put_be16(rec + 80, ic->ext[1].count);
            put_be16(rec + 82, ic->ext[2].start);
            put_be16(rec + 84, ic->ext[2].count);
            {
                uint32_t spb = h->al_blk_siz / 512U;
                if (hfs_write_al(h, h->cat_start + (n / spb), n % spb, node) != 0)
                    return -1;
            }
            return 0;
        }
        if (n == last)
            break;
        n = be32(node + 0);
        if (n == 0)
            break;
    }
    return -1;
}

static int hfs_split_parent(const char *rel, uint32_t *parent, char *leaf, hfs_state_t *h)
{
    char copy[VFS_MAX_PATH];
    char *slash;
    hfs_find_t dir;

    kstrncpy(copy, rel[0] == '/' ? rel + 1 : rel, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    slash = kstrrchr(copy, '/');
    if (!slash) {
        *parent = HFS_ROOT_CNID;
        kstrncpy(leaf, copy, 31);
        leaf[31] = '\0';
        return leaf[0] ? 0 : -1;
    }
    *slash = '\0';
    kstrncpy(leaf, slash + 1, 31);
    leaf[31] = '\0';
    if (hfs_resolve(h, copy, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;
    *parent = dir.cnid;
    return leaf[0] ? 0 : -1;
}

static int hfs_create(vfs_mount_t *mnt, const char *rel, uint16_t mode, uint32_t *out_ino)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    uint32_t parent, cnid;
    char leaf[32];
    uint16_t al = 0;
    uint8_t typ = S_ISDIR(mode) ? 1 : 2;
    hfs_ext_t ext[3];

    if (hfs_split_parent(rel, &parent, leaf, h) != 0)
        return -1;
    cnid = g_hfs_next_cnid++;
    kmemset(ext, 0, sizeof(ext));
    if (typ == 2) {
        if (hfs_bm_alloc(h, &al) != 0)
            return -1;
        ext[0].start = al;
        ext[0].count = 1;
    }
    if (hfs_cat_append(h, parent, leaf, typ, cnid, al) != 0)
        return -1;
    if (typ == 1 && hfs_cat_append_thread(h, cnid, parent, leaf) != 0)
        return -1;
    hic_put(cnid, parent, S_ISDIR(mode) ? (S_IFDIR | 0755) : (S_IFREG | 0644),
            0, 0, ext, leaf);
    if (hfs_sync(mnt) != 0)
        return -1;
    if (out_ino)
        *out_ino = cnid;
    return 0;
}

static int hfs_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    hfs_icache_t *ic = hic_get(ino);
    (void)mnt;
    if (!ic)
        return -1;
    ic->size = new_size;
    return 0;
}

static int hfs_unlink(vfs_mount_t *mnt, const char *rel)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    hfs_find_t f;
    hfs_icache_t *ic;
    uint8_t node[512];
    uint32_t n, first, last, recs, i;

    if (hfs_resolve(h, rel, &f) != 0)
        return -1;
    ic = hic_get(f.cnid);
    if (ic)
        ic->used = false;
    if (hfs_cat_read_node(h, 0, node) != 0)
        return -1;
    first = be32(node + 24);
    last = be32(node + 28);
    n = first ? first : 1;
    while (n) {
        if (hfs_cat_read_node(h, n, node) != 0)
            return -1;
        recs = be16(node + 10);
        for (i = 0; i < recs; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint8_t *key;
            char nm[32];
            if (off < 14 || off >= 500)
                continue;
            key = node + off;
            if (be32(key + 2) != f.parent || key[6] == 0)
                continue;
            hfs_copy_name(nm, key);
            if (kstrcmp(nm, f.name) != 0)
                continue;
            key[6] = 0;
            {
                uint32_t spb = h->al_blk_siz / 512U;
                if (hfs_write_al(h, h->cat_start + (n / spb), n % spb, node) != 0)
                    return -1;
            }
            return 0;
        }
        if (n == last)
            break;
        n = be32(node + 0);
        if (n == 0)
            break;
    }
    return 0;
}

static int hfs_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->fs_name, "hfs");
    out->total_blocks = h->nm_al_blks;
    out->block_size = h->al_blk_siz;
    return 0;
}

static int hfs_label(vfs_mount_t *mnt, char *out, uint32_t cap)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    if (!out || cap == 0)
        return -1;
    kstrncpy(out, h->label[0] ? h->label : "HFS", cap - 1);
    out[cap - 1] = '\0';
    return 0;
}

static int hfs_cat_write_node(hfs_state_t *h, uint32_t node, const uint8_t *buf)
{
    uint32_t spb = h->al_blk_siz / 512U;
    return hfs_write_al(h, h->cat_start + (node / spb), node % spb, buf);
}

/* Rename the root folder record, which sorts first in the catalog. */
static int hfs_cat_rename_root(uint8_t *node, const char *label, uint8_t nlen)
{
    uint16_t recs = be16(node + 10);
    uint16_t off, next, end, ksz, old_ksz, i;
    uint8_t *key;
    int delta;

    if (recs == 0 || recs > 60)
        return -1;
    off = be16(node + 510);
    next = be16(node + 508);
    end = be16(node + 512 - 2 * (recs + 1));
    if (off != 14 || next > end || end > 512 - 2 * (recs + 1))
        return -1;
    key = node + off;
    old_ksz = (uint16_t)((key[0] + 2) & ~1);
    if (be32(key + 2) != 1 || off + old_ksz + 70 != next ||
        key[old_ksz] != 1 || be32(key + old_ksz + 6) != HFS_ROOT_CNID)
        return -1;
    ksz = (uint16_t)((8 + nlen) & ~1);
    delta = (int)ksz - (int)old_ksz;
    if ((int)end + delta > 512 - 2 * (recs + 1))
        return -1;
    kmemmove(key + ksz, key + old_ksz, (size_t)(end - off - old_ksz));
    if (delta < 0)
        kmemset(node + end + delta, 0, (size_t)-delta);
    kmemset(key, 0, ksz);
    key[0] = (uint8_t)(6 + nlen);
    put_be32(key + 2, 1);
    key[6] = nlen;
    kmemcpy(key + 7, label, nlen);
    for (i = 1; i <= recs; i++) {
        uint8_t *p = node + 512 - 2 * (i + 1);
        put_be16(p, (uint16_t)(be16(p) + delta));
    }
    return 0;
}

static int hfs_set_label(vfs_mount_t *mnt, const char *label)
{
    hfs_state_t *h = (hfs_state_t *)mnt->fs_data;
    uint8_t node[512];
    uint8_t nlen = (uint8_t)kstrlen(label);
    uint32_t n, last, i, recs;
    int done = 0;

    if (nlen == 0 || nlen > 27 || kstrchr(label, ':'))
        return -1;
    if (hfs_cat_read_node(h, 0, node) != 0)
        return -1;
    /* Deeper trees keep a copy of the key in index nodes. */
    if (be16(node + 14) != 1 || be16(node + 32) != 512)
        return -1;
    n = be32(node + 24);
    last = be32(node + 28);
    if (!n || hfs_cat_read_node(h, n, node) != 0 ||
        hfs_cat_rename_root(node, label, nlen) != 0)
        return -1;
    while (!done) {
        recs = be16(node + 10);
        for (i = 0; i < recs && i < 60; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint8_t *key = node + off, *rec;
            if (off < 14 || off > 512 - 8 - 46)
                continue;
            rec = key + ((key[0] + 2) & ~1);
            if (be32(key + 2) != HFS_ROOT_CNID || key[6] != 0 ||
                rec + 46 > node + 512 || rec[0] != 3)
                continue;
            rec[14] = nlen;
            kmemset(rec + 15, 0, 31);
            kmemcpy(rec + 15, label, nlen);
            done = 1;
            break;
        }
        if (hfs_cat_write_node(h, n, node) != 0)
            return -1;
        if (done || n == last || !(n = be32(node)))
            break;
        if (hfs_cat_read_node(h, n, node) != 0)
            return -1;
    }
    for (i = 0; i < 2; i++) {
        uint32_t lba = i ? h->dev->num_sectors - 2U : 2U;
        if (blk_read(h->dev, lba, 1, node) != 0)
            return -1;
        if (be16(node) != HFS_SIG) {
            if (i)
                break;
            return -1;
        }
        node[36] = nlen;
        kmemset(node + 37, 0, 27);
        kmemcpy(node + 37, label, nlen);
        if (blk_write(h->dev, lba, 1, node) != 0)
            return -1;
    }
    kstrcpy(h->label, label);
    return 0;
}

static void hfs_btree_header(uint8_t *node, uint16_t total, uint16_t free_n,
                             uint32_t root, uint32_t nrecs, uint32_t first,
                             uint32_t last, uint16_t keylen, uint16_t depth)
{
    kmemset(node, 0, 512);
    node[8] = 1;
    put_be16(node + 10, 3);
    put_be16(node + 14, depth);
    put_be32(node + 16, root);
    put_be32(node + 20, nrecs);
    put_be32(node + 24, first);
    put_be32(node + 28, last);
    put_be16(node + 32, 512);
    put_be16(node + 34, keylen);
    put_be32(node + 36, total);
    put_be32(node + 40, free_n);
    put_be16(node + 504, 504);
    put_be16(node + 506, 248);
    put_be16(node + 508, 120);
    put_be16(node + 510, 14);
}

static int hfs_format(blk_dev_t *dev, const char *label)
{
    uint8_t sec[512];
    uint32_t total, al_blks, i;
    const char *vol = (label && label[0]) ? label : "untitled";
    uint8_t nlen = (uint8_t)kstrlen(vol);
    uint16_t xt_blocks = 4, ct_blocks = 4;
    uint16_t al_bl_st = 4;

    if (!dev || dev->num_sectors < 64)
        return -1;
    total = dev->num_sectors;
    al_blks = total - (uint32_t)al_bl_st - 2U;
    if (nlen > 27)
        nlen = 27;

    kmemset(sec, 0, 512);
    if (dev->scsi_id == 0xFF) {
        /* Boot blocks, MDB, bitmap, extents, catalog, and alternate MDB. */
        for (i = 0; i < 16U; i++) {
            if (blk_write(dev, i, 1, sec) != 0)
                return -1;
        }
        if (blk_write(dev, total - 2U, 1, sec) != 0)
            return -1;
        if (blk_write(dev, total - 1U, 1, sec) != 0)
            return -1;
    } else {
        for (i = 0; i < total; i++) {
            if (blk_write(dev, i, 1, sec) != 0)
                return -1;
        }
    }

    kmemset(sec, 0, 512);
    put_be16(sec + 0, HFS_SIG);
    put_be16(sec + 10, 0x0100);
    put_be16(sec + 14, 3);
    put_be16(sec + 18, (uint16_t)al_blks);
    put_be32(sec + 20, 512);
    put_be32(sec + 24, 2048);
    put_be16(sec + 28, al_bl_st);
    put_be32(sec + 30, 16);
    put_be16(sec + 34, (uint16_t)(al_blks - xt_blocks - ct_blocks));
    sec[36] = nlen;
    kmemcpy(sec + 37, vol, nlen);
    put_be32(sec + 130, xt_blocks * 512U);
    put_be16(sec + 134, 0);
    put_be16(sec + 136, xt_blocks);
    put_be32(sec + 146, ct_blocks * 512U);
    put_be16(sec + 150, xt_blocks);
    put_be16(sec + 152, ct_blocks);
    if (blk_write(dev, 2, 1, sec) != 0)
        return -1;
    if (blk_write(dev, total - 2U, 1, sec) != 0)
        return -1;

    kmemset(sec, 0, 512);
    sec[0] = 0xFF;
    if (blk_write(dev, 3, 1, sec) != 0)
        return -1;

    hfs_btree_header(sec, xt_blocks, xt_blocks - 1, 0, 0, 0, 0, 7, 0);
    if (blk_write(dev, 4, 1, sec) != 0)
        return -1;

    hfs_btree_header(sec, ct_blocks, ct_blocks - 2, 1, 2, 1, 1, 37, 1);
    if (blk_write(dev, 8, 1, sec) != 0)
        return -1;

    /* Catalog root leaf: folder + thread */
    kmemset(sec, 0, 512);
    sec[8] = 0xFF;
    sec[9] = 1;
    put_be16(sec + 10, 2);
    {
        uint8_t key0[40];
        uint8_t rec0[70];
        uint8_t key1[8];
        uint8_t rec1[46];
        uint16_t k0, off0 = 14, off1, free_off;
        kmemset(key0, 0, sizeof(key0));
        key0[0] = (uint8_t)(6 + nlen);
        put_be32(key0 + 2, 1);
        key0[6] = nlen;
        kmemcpy(key0 + 7, vol, nlen);
        k0 = (uint16_t)(1 + key0[0]);
        if (k0 & 1)
            k0++;
        kmemset(rec0, 0, sizeof(rec0));
        rec0[0] = 1;
        put_be32(rec0 + 6, HFS_ROOT_CNID);
        kmemcpy(sec + off0, key0, k0);
        kmemcpy(sec + off0 + k0, rec0, 70);
        off1 = (uint16_t)(off0 + k0 + 70);
        kmemset(key1, 0, sizeof(key1));
        key1[0] = 6;
        put_be32(key1 + 2, HFS_ROOT_CNID);
        kmemset(rec1, 0, sizeof(rec1));
        rec1[0] = 3;
        put_be32(rec1 + 10, 1);
        rec1[14] = nlen;
        kmemcpy(rec1 + 15, vol, nlen);
        kmemcpy(sec + off1, key1, 8);
        kmemcpy(sec + off1 + 8, rec1, 46);
        free_off = (uint16_t)(off1 + 8 + 46);
        put_be16(sec + 506, free_off);
        put_be16(sec + 508, off1);
        put_be16(sec + 510, off0);
    }
    return blk_write(dev, 9, 1, sec);
}

const fs_ops_t hfs_ops = {
    .name     = "hfs",
    .mount    = hfs_mount,
    .umount   = hfs_umount,
    .stat     = hfs_stat,
    .readdir  = hfs_readdir,
    .read     = hfs_read,
    .write    = hfs_write,
    .create   = hfs_create,
    .truncate = hfs_truncate,
    .unlink   = hfs_unlink,
    .statfs   = hfs_statfs,
    .format   = hfs_format,
    .label    = hfs_label,
    .set_label = hfs_set_label,
    .sync     = hfs_sync,
};
