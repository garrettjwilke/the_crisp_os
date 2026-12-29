/*
 * the crisp kernel — HFS+ driver
 *
 * Mounts, lists, reads, writes, and formats HFS+ volumes. Names are stored
 * as UTF-16BE and exposed as ASCII with '?' for non-ASCII code points.
 */
#include "crisp.h"
#include "vfs.h"
#include "kstring.h"

#define HFSP_SIG     0x482B /* 'H+' */
#define HFSP_SIGX    0x4858 /* 'HX' */
#define HFSP_MAX     4
#define HFSP_ICACHE  24

typedef struct {
    uint32_t start;
    uint32_t count;
} hfsp_ext_t;

typedef struct {
    blk_dev_t *dev;
    uint32_t   blk_size;
    uint32_t   total_blks;
    uint32_t   cat_start;
    uint32_t   cat_blocks;
    uint32_t   next_cnid;
    char       label[32];
} hfsp_state_t;

typedef struct {
    bool      used;
    uint32_t  cnid;
    uint32_t  parent;
    uint32_t  size;
    uint16_t  mode;
    hfsp_ext_t ext[8];
    char      name[64];
} hfsp_ic_t;

static hfsp_state_t g_hp[HFSP_MAX];
static bool         g_hp_used[HFSP_MAX];
static hfsp_ic_t    g_hic[HFSP_ICACHE];
static uint8_t      g_sec[512];

static int hp_cat_update_file(hfsp_state_t *h, uint32_t cnid, uint32_t size,
                              const hfsp_ext_t *ext);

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

static uint32_t hp_lba(const hfsp_state_t *h, uint32_t blk, uint32_t sec)
{
    return blk * (h->blk_size / 512U) + sec;
}

static hfsp_ic_t *hic_get(uint32_t cnid)
{
    int i;
    for (i = 0; i < HFSP_ICACHE; i++) {
        if (g_hic[i].used && g_hic[i].cnid == cnid)
            return &g_hic[i];
    }
    return NULL;
}

static hfsp_ic_t *hic_put(uint32_t cnid, uint32_t parent, uint16_t mode,
                          uint32_t size, const hfsp_ext_t *ext, const char *name)
{
    int i, slot = 0;
    for (i = 0; i < HFSP_ICACHE; i++) {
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
    if (ext)
        kmemcpy(g_hic[slot].ext, ext, sizeof(g_hic[slot].ext));
    if (name)
        kstrncpy(g_hic[slot].name, name, 63);
    return &g_hic[slot];
}

static int hp_read_node(hfsp_state_t *h, uint32_t node, uint8_t *buf)
{
    uint32_t spb = h->blk_size / 512U;
    uint32_t blk = h->cat_start + (node / spb);
    uint32_t off = node % spb;
    return blk_read(h->dev, hp_lba(h, blk, off), 1, buf);
}

static int hp_write_node(hfsp_state_t *h, uint32_t node, const uint8_t *buf)
{
    uint32_t spb = h->blk_size / 512U;
    uint32_t blk = h->cat_start + (node / spb);
    uint32_t off = node % spb;
    return blk_write(h->dev, hp_lba(h, blk, off), 1, buf);
}

static void utf16_to_ascii(char *out, uint32_t cap, const uint8_t *u, uint16_t nchars)
{
    uint32_t i, n = 0;
    for (i = 0; i < nchars && n + 1 < cap; i++) {
        uint16_t ch = be16(u + i * 2);
        out[n++] = (ch >= 32 && ch < 127) ? (char)ch : '?';
    }
    out[n] = '\0';
}

typedef struct {
    uint32_t parent;
    uint32_t want_index;
    uint32_t seen;
    int found;
    uint32_t cnid;
    uint16_t mode;
    uint32_t size;
    hfsp_ext_t ext[8];
    char name[64];
    const char *want;
} hp_find_t;

static int hp_cb(hfsp_state_t *h, uint32_t parent, const uint8_t *key,
                 const uint8_t *rec, hp_find_t *f)
{
    uint16_t nchars = be16(key + 6);
    char nm[64];
    int16_t typ;
    (void)h;
    if (parent != f->parent || nchars == 0)
        return 0;
    utf16_to_ascii(nm, sizeof(nm), key + 8, nchars);
    typ = (int16_t)be16(rec);
    if (typ != 1 && typ != 2)
        return 0;
    if (f->want) {
        if (kstrcmp(nm, f->want) != 0)
            return 0;
    } else if (f->seen++ != f->want_index) {
        return 0;
    }
    f->found = 1;
    kstrncpy(f->name, nm, 63);
    f->cnid = be32(rec + 8);
    f->mode = (typ == 1) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    f->size = (typ == 2) ? be32(rec + 88 + 4) : 0; /* data fork logical size lo */
    if (typ == 2) {
        int i;
        f->size = be32(rec + 88); /* logicalSize high ignored; use low via +4? */
        f->size = be32(rec + 92);
        for (i = 0; i < 8; i++) {
            f->ext[i].start = be32(rec + 96 + i * 8);
            f->ext[i].count = be32(rec + 100 + i * 8);
        }
    }
    return 1;
}

static int hp_walk(hfsp_state_t *h, hp_find_t *f)
{
    uint8_t node[512];
    uint32_t n, first, last, recs, i;

    if (hp_read_node(h, 0, node) != 0)
        return -1;
    first = be32(node + 24);
    last = be32(node + 28);
    n = first ? first : be32(node + 16);
    while (n) {
        if (hp_read_node(h, n, node) != 0)
            return -1;
        recs = be16(node + 10);
        for (i = 0; i < recs; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint16_t klen;
            const uint8_t *key, *rec;
            uint32_t parent;
            if (off < 14 || off >= 500)
                continue;
            key = node + off;
            klen = be16(key);
            parent = be32(key + 2);
            rec = key + 2 + klen;
            if (((2 + klen) & 1) != 0)
                rec++;
            if (hp_cb(h, parent, key, rec, f))
                return 0;
        }
        if (n == last)
            break;
        n = be32(node);
        if (!n)
            break;
    }
    return 0;
}

static int hp_resolve(hfsp_state_t *h, const char *rel, hp_find_t *out)
{
    char copy[VFS_MAX_PATH];
    char *p, *slash;
    uint32_t parent = 1;
    hp_find_t cur;

    kmemset(out, 0, sizeof(*out));
    if (!rel || !rel[0] || (rel[0] == '/' && !rel[1])) {
        out->cnid = 2;
        out->mode = S_IFDIR | 0755;
        kstrcpy(out->name, h->label);
        hic_put(2, 1, out->mode, 0, NULL, h->label);
        return 0;
    }
    kstrncpy(copy, rel[0] == '/' ? rel + 1 : rel, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    p = copy;
    cur.cnid = 2;
    cur.mode = S_IFDIR | 0755;
    while (*p) {
        slash = kstrchr(p, '/');
        if (slash)
            *slash = '\0';
        if (p[0] && kstrcmp(p, ".") != 0) {
            kmemset(&cur, 0, sizeof(cur));
            cur.parent = parent;
            cur.want = p;
            hp_walk(h, &cur);
            if (!cur.found)
                return -1;
            hic_put(cur.cnid, parent, cur.mode, cur.size, cur.ext, cur.name);
        }
        parent = cur.cnid;
        if (!slash)
            break;
        p = slash + 1;
    }
    *out = cur;
    return 0;
}

static int hp_mount(vfs_mount_t *mnt, blk_dev_t *dev)
{
    int i, slot = -1;
    hfsp_state_t *h;
    uint16_t sig;

    if (!dev || blk_read(dev, 2, 1, g_sec) != 0)
        return -1;
    sig = be16(g_sec);
    if (sig != HFSP_SIG && sig != HFSP_SIGX)
        return -1;
    for (i = 0; i < HFSP_MAX; i++) {
        if (!g_hp_used[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    h = &g_hp[slot];
    kmemset(h, 0, sizeof(*h));
    h->dev = dev;
    h->blk_size = be32(g_sec + 40);
    h->total_blks = be32(g_sec + 44);
    h->next_cnid = be32(g_sec + 64);
    /* catalog file fork starts at offset 272 in the volume header */
    h->cat_blocks = be32(g_sec + 272 + 12);
    h->cat_start = be32(g_sec + 272 + 16);
    if (h->blk_size < 512 || (h->blk_size & 511U))
        return -1;
    kstrcpy(h->label, "HFS+");
    {
        hp_find_t root;
        kmemset(&root, 0, sizeof(root));
        root.parent = 1;
        hp_walk(h, &root);
        if (root.found && root.name[0])
            kstrncpy(h->label, root.name, sizeof(h->label) - 1);
    }
    g_hp_used[slot] = true;
    mnt->fs_data = h;
    return 0;
}

static int hp_umount(vfs_mount_t *mnt)
{
    int i;
    for (i = 0; i < HFSP_MAX; i++) {
        if (g_hp_used[i] && mnt->fs_data == &g_hp[i])
            g_hp_used[i] = false;
    }
    return 0;
}

static int hp_stat(vfs_mount_t *mnt, const char *rel, vfs_stat_t *st)
{
    hp_find_t f;
    if (hp_resolve((hfsp_state_t *)mnt->fs_data, rel, &f) != 0)
        return -1;
    st->ino = f.cnid;
    st->mode = f.mode;
    st->links = 1;
    st->size = f.size;
    st->mtime = 0;
    return 0;
}

static int hp_readdir(vfs_mount_t *mnt, const char *rel, uint32_t index, vfs_dirent_t *out)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    hp_find_t dir, f;
    if (hp_resolve(h, rel, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;
    kmemset(&f, 0, sizeof(f));
    f.parent = dir.cnid;
    f.want_index = index;
    hp_walk(h, &f);
    if (!f.found)
        return -1;
    out->ino = f.cnid;
    out->mode = f.mode;
    out->size = f.size;
    out->mtime = 0;
    kstrncpy(out->name, f.name, VFS_MAX_NAME - 1);
    hic_put(f.cnid, dir.cnid, f.mode, f.size, f.ext, f.name);
    return 0;
}

static int hp_map(hfsp_state_t *h, hfsp_ic_t *ic, uint32_t off, uint32_t *lba, uint32_t *soff)
{
    uint32_t skip = off / h->blk_size;
    uint32_t i, seen = 0;
    for (i = 0; i < 8; i++) {
        if (skip < seen + ic->ext[i].count) {
            uint32_t blk = ic->ext[i].start + (skip - seen);
            *lba = hp_lba(h, blk, (off % h->blk_size) / 512U);
            *soff = off & 511U;
            return 0;
        }
        seen += ic->ext[i].count;
    }
    return -1;
}

static int hp_read(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, void *buf, uint32_t len)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    hfsp_ic_t *ic = hic_get(ino);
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
        if (hp_map(h, ic, offset + done, &lba, &soff) != 0)
            break;
        if (blk_read(h->dev, lba, 1, g_sec) != 0)
            return -1;
        chunk = 512U - soff;
        if (chunk > len - done)
            chunk = len - done;
        kmemcpy(dst + done, g_sec + soff, chunk);
        done += chunk;
    }
    return (int)done;
}

static int hp_write(vfs_mount_t *mnt, uint32_t ino, uint32_t offset, const void *buf, uint32_t len)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    hfsp_ic_t *ic = hic_get(ino);
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t done = 0;
    if (!ic || S_ISDIR(ic->mode))
        return -1;
    while (done < len) {
        uint32_t lba, soff, chunk;
        if (hp_map(h, ic, offset + done, &lba, &soff) != 0)
            return done ? (int)done : -1;
        if (blk_read(h->dev, lba, 1, g_sec) != 0)
            return -1;
        chunk = 512U - soff;
        if (chunk > len - done)
            chunk = len - done;
        kmemcpy(g_sec + soff, src + done, chunk);
        if (blk_write(h->dev, lba, 1, g_sec) != 0)
            return -1;
        done += chunk;
    }
    if (offset + done > ic->size)
        ic->size = offset + done;
    hp_cat_update_file(h, ino, ic->size, ic->ext);
    return (int)done;
}

static int hp_split_parent(hfsp_state_t *h, const char *rel, uint32_t *parent, char *leaf)
{
    char copy[VFS_MAX_PATH];
    char *slash;
    hp_find_t dir;

    kstrncpy(copy, rel[0] == '/' ? rel + 1 : rel, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    slash = kstrrchr(copy, '/');
    if (!slash) {
        *parent = 2;
        kstrncpy(leaf, copy, 63);
        leaf[63] = '\0';
        return leaf[0] ? 0 : -1;
    }
    *slash = '\0';
    kstrncpy(leaf, slash + 1, 63);
    leaf[63] = '\0';
    if (hp_resolve(h, copy, &dir) != 0 || !S_ISDIR(dir.mode))
        return -1;
    *parent = dir.cnid;
    return leaf[0] ? 0 : -1;
}

static int hp_cat_append(hfsp_state_t *h, uint32_t parent, const char *name,
                         int16_t typ, uint32_t cnid, uint32_t ext_start)
{
    uint8_t node[512];
    uint8_t key[80];
    uint8_t rec[248];
    uint16_t nlen = (uint16_t)kstrlen(name);
    uint16_t klen, ksz, rsz, recs, free_off, need, i;
    uint32_t leaf;

    if (nlen == 0 || nlen > 31)
        return -1;
    if (hp_read_node(h, 0, node) != 0)
        return -1;
    leaf = be32(node + 28);
    if (leaf == 0)
        leaf = 1;
    if (hp_read_node(h, leaf, node) != 0)
        return -1;
    recs = be16(node + 10);
    free_off = be16(node + 512 - 2 * (recs + 1));
    klen = (uint16_t)(6 + nlen * 2);
    ksz = (uint16_t)(2 + klen);
    if (ksz & 1)
        ksz++;
    rsz = (typ == 1) ? 88 : 248;
    need = (uint16_t)(ksz + rsz + 2);
    if ((uint32_t)free_off + need + 2U * (recs + 2) >= 512U)
        return -1;
    kmemset(key, 0, sizeof(key));
    put_be16(key, klen);
    put_be32(key + 2, parent);
    put_be16(key + 6, nlen);
    for (i = 0; i < nlen; i++)
        put_be16(key + 8 + i * 2, (uint8_t)name[i]);
    kmemset(rec, 0, sizeof(rec));
    put_be16(rec, (uint16_t)typ);
    put_be32(rec + 8, cnid);
    if (typ == 2 && ext_start) {
        put_be32(rec + 92, 0);
        put_be32(rec + 96, ext_start);
        put_be32(rec + 100, 1);
    }
    kmemcpy(node + free_off, key, ksz);
    kmemcpy(node + free_off + ksz, rec, rsz);
    recs++;
    put_be16(node + 10, recs);
    put_be16(node + 512 - 2 * recs, free_off);
    put_be16(node + 512 - 2 * (recs + 1), (uint16_t)(free_off + ksz + rsz));
    return hp_write_node(h, leaf, node);
}

static int hp_cat_update_file(hfsp_state_t *h, uint32_t cnid, uint32_t size,
                              const hfsp_ext_t *ext)
{
    uint8_t node[512];
    uint32_t n, first, last, recs, i;

    if (hp_read_node(h, 0, node) != 0)
        return -1;
    first = be32(node + 24);
    last = be32(node + 28);
    n = first ? first : 1;
    while (n) {
        if (hp_read_node(h, n, node) != 0)
            return -1;
        recs = be16(node + 10);
        for (i = 0; i < recs; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint16_t klen;
            uint8_t *rec;
            if (off < 14 || off >= 500)
                continue;
            klen = be16(node + off);
            rec = node + off + 2 + klen;
            if (((2 + klen) & 1) != 0)
                rec++;
            if ((int16_t)be16(rec) != 2 || be32(rec + 8) != cnid)
                continue;
            put_be32(rec + 92, size);
            if (ext) {
                put_be32(rec + 96, ext[0].start);
                put_be32(rec + 100, ext[0].count);
            }
            return hp_write_node(h, n, node);
        }
        if (n == last)
            break;
        n = be32(node);
        if (!n)
            break;
    }
    return -1;
}

static int hp_create(vfs_mount_t *mnt, const char *rel, uint16_t mode, uint32_t *out_ino)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    uint32_t parent, cnid, ext_start = 0;
    char leaf[64];
    int16_t typ = S_ISDIR(mode) ? 1 : 2;
    hfsp_ext_t ext[8];
    uint8_t hdr[512];

    if (hp_split_parent(h, rel, &parent, leaf) != 0)
        return -1;
    cnid = h->next_cnid ? h->next_cnid : 16;
    h->next_cnid = cnid + 1;
    kmemset(ext, 0, sizeof(ext));
    if (typ == 2) {
        ext_start = 16 + (cnid - 16);
        if (ext_start >= h->total_blks)
            return -1;
        ext[0].start = ext_start;
        ext[0].count = 1;
    }
    if (hp_cat_append(h, parent, leaf, typ, cnid, ext_start) != 0)
        return -1;
    if (blk_read(h->dev, 2, 1, hdr) == 0) {
        put_be32(hdr + 64, h->next_cnid);
        blk_write(h->dev, 2, 1, hdr);
    }
    hic_put(cnid, parent, S_ISDIR(mode) ? (S_IFDIR | 0755) : (S_IFREG | 0644),
            0, ext, leaf);
    if (out_ino)
        *out_ino = cnid;
    return 0;
}

static int hp_truncate(vfs_mount_t *mnt, uint32_t ino, uint32_t new_size)
{
    hfsp_ic_t *ic = hic_get(ino);
    (void)mnt;
    if (!ic)
        return -1;
    ic->size = new_size;
    return 0;
}

static int hp_unlink(vfs_mount_t *mnt, const char *rel)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    hp_find_t f;
    hfsp_ic_t *ic;
    uint8_t node[512];
    uint32_t n, first, last, recs, i;

    if (hp_resolve(h, rel, &f) != 0)
        return -1;
    ic = hic_get(f.cnid);
    if (ic)
        ic->used = false;
    if (hp_read_node(h, 0, node) != 0)
        return -1;
    first = be32(node + 24);
    last = be32(node + 28);
    n = first ? first : 1;
    while (n) {
        if (hp_read_node(h, n, node) != 0)
            return -1;
        recs = be16(node + 10);
        for (i = 0; i < recs; i++) {
            uint16_t off = be16(node + 512 - 2 * (i + 1));
            uint16_t nchars;
            char nm[64];
            if (off < 14 || off >= 500)
                continue;
            if (be32(node + off + 2) != f.parent)
                continue;
            nchars = be16(node + off + 6);
            utf16_to_ascii(nm, sizeof(nm), node + off + 8, nchars);
            if (kstrcmp(nm, f.name) != 0)
                continue;
            put_be16(node + off + 6, 0);
            return hp_write_node(h, n, node);
        }
        if (n == last)
            break;
        n = be32(node);
        if (!n)
            break;
    }
    return -1;
}

static int hp_statfs(vfs_mount_t *mnt, vfs_statfs_t *out)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    kmemset(out, 0, sizeof(*out));
    kstrcpy(out->fs_name, "hfs+");
    out->total_blocks = h->total_blks;
    out->block_size = h->blk_size;
    return 0;
}

static int hp_label(vfs_mount_t *mnt, char *out, uint32_t cap)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    kstrncpy(out, h->label, cap - 1);
    out[cap - 1] = '\0';
    return 0;
}

static int hp_set_label(vfs_mount_t *mnt, const char *label)
{
    hfsp_state_t *h = (hfsp_state_t *)mnt->fs_data;
    uint8_t node[512];
    uint16_t nlen = (uint16_t)kstrlen(label);
    uint16_t recs, off, next, end, ksz, old_ksz, i;
    uint8_t *key;
    uint32_t n;
    int delta;

    if (nlen == 0 || nlen > 27 || hp_read_node(h, 0, node) != 0)
        return -1;
    /* Only the single-leaf, 512-byte-node layout this driver creates. */
    if (be16(node + 14) != 1 || be16(node + 32) != 512)
        return -1;
    n = be32(node + 24);
    if (!n || hp_read_node(h, n, node) != 0)
        return -1;
    recs = be16(node + 10);
    if (recs == 0 || recs > 20)
        return -1;
    off = be16(node + 510);
    next = be16(node + 508);
    end = be16(node + 512 - 2 * (recs + 1));
    if (off != 14 || next > end || end > 512 - 2 * (recs + 1))
        return -1;
    key = node + off;
    old_ksz = (uint16_t)(2 + be16(key));
    if (be32(key + 2) != 1 || (uint32_t)off + old_ksz + 88U != next ||
        be16(key + old_ksz) != 1)
        return -1;
    ksz = (uint16_t)(8 + nlen * 2);
    delta = (int)ksz - (int)old_ksz;
    if ((int)end + delta > 512 - 2 * (recs + 1))
        return -1;
    kmemmove(key + ksz, key + old_ksz, (size_t)(end - off - old_ksz));
    if (delta < 0)
        kmemset(node + end + delta, 0, (size_t)-delta);
    put_be16(key, (uint16_t)(ksz - 2));
    put_be16(key + 6, nlen);
    for (i = 0; i < nlen; i++)
        put_be16(key + 8 + i * 2, (uint8_t)label[i]);
    for (i = 1; i <= recs; i++) {
        uint8_t *p = node + 512 - 2 * (i + 1);
        put_be16(p, (uint16_t)(be16(p) + delta));
    }
    if (hp_write_node(h, n, node) != 0)
        return -1;
    kstrcpy(h->label, label);
    return 0;
}

static int hp_format(blk_dev_t *dev, const char *label)
{
    uint8_t sec[512];
    uint32_t total, i;
    uint32_t blk_size = 4096;
    uint32_t total_blks;

    if (!dev || dev->num_sectors < 256)
        return -1;
    total = dev->num_sectors;
    total_blks = total / (blk_size / 512U);
    for (i = 0; i < total; i++) {
        kmemset(sec, 0, 512);
        if (blk_write(dev, i, 1, sec) != 0)
            return -1;
    }
    kmemset(sec, 0, 512);
    put_be16(sec + 0, HFSP_SIG);
    put_be16(sec + 2, 4);
    put_be32(sec + 40, blk_size);
    put_be32(sec + 44, total_blks);
    put_be32(sec + 48, total_blks > 16 ? total_blks - 16 : 0);
    put_be32(sec + 64, 16);
    /* catalog file: 4 blocks starting at block 8 */
    put_be32(sec + 272 + 12, 4);
    put_be32(sec + 272 + 16, 8);
    put_be32(sec + 272 + 20, 4);
    if (blk_write(dev, 2, 1, sec) != 0)
        return -1;
    if (blk_write(dev, total - 2U, 1, sec) != 0)
        return -1;
    {
        uint8_t node[512];
        uint8_t key[64];
        uint8_t rec[88];
        const char *vol = (label && label[0]) ? label : "untitled";
        uint16_t nlen = (uint16_t)kstrlen(vol);
        uint16_t i, klen, ksz, free_off;
        uint32_t cat_lba = 8U * (blk_size / 512U);

        if (nlen > 27)
            nlen = 27;
        kmemset(node, 0, 512);
        node[8] = 1;
        put_be16(node + 10, 3);
        put_be16(node + 14, 1);
        put_be32(node + 16, 1);
        put_be32(node + 20, 1);
        put_be32(node + 24, 1);
        put_be32(node + 28, 1);
        put_be16(node + 32, 512);
        put_be16(node + 504, 504);
        put_be16(node + 506, 248);
        put_be16(node + 508, 120);
        put_be16(node + 510, 14);
        if (blk_write(dev, cat_lba, 1, node) != 0)
            return -1;

        kmemset(node, 0, 512);
        node[8] = 0xFF;
        put_be16(node + 10, 1);
        put_be16(node + 14, 1);
        kmemset(key, 0, sizeof(key));
        klen = (uint16_t)(6 + nlen * 2);
        put_be16(key, klen);
        put_be32(key + 2, 1);
        put_be16(key + 6, nlen);
        for (i = 0; i < nlen; i++)
            put_be16(key + 8 + i * 2, (uint8_t)vol[i]);
        ksz = (uint16_t)(2 + klen);
        if (ksz & 1)
            ksz++;
        kmemset(rec, 0, sizeof(rec));
        put_be16(rec, 1);
        put_be32(rec + 8, 2);
        free_off = 14;
        kmemcpy(node + free_off, key, ksz);
        kmemcpy(node + free_off + ksz, rec, 88);
        put_be16(node + 512 - 2, 14);
        put_be16(node + 512 - 4, (uint16_t)(free_off + ksz + 88));
        if (blk_write(dev, cat_lba + 1U, 1, node) != 0)
            return -1;
    }
    return 0;
}

const fs_ops_t hfsplus_ops = {
    .name     = "hfs+",
    .mount    = hp_mount,
    .umount   = hp_umount,
    .stat     = hp_stat,
    .readdir  = hp_readdir,
    .read     = hp_read,
    .write    = hp_write,
    .create   = hp_create,
    .truncate = hp_truncate,
    .unlink   = hp_unlink,
    .statfs   = hp_statfs,
    .format   = hp_format,
    .label    = hp_label,
    .set_label = hp_set_label,
};
