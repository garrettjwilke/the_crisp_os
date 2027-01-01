/*
 * the crisp kernel — unified font registry (Mac ROM + Terminus + /etc/fonts/)
 */
#include "font.h"
#include "rom.h"
#include "vfs.h"
#include "kalloc.h"
#include "kstring.h"
#include "font_terminus_8x14.h"

#define FONT_SRC_STATIC 0
#define FONT_SRC_ROM    1
#define FONT_SRC_DISK   2

typedef struct __attribute__((packed)) {
    char     magic[4];
    uint16_t version;
    uint16_t flags;
    uint8_t  first_char;
    uint8_t  glyph_count;
    uint8_t  height;
    uint8_t  ascent;
    uint8_t  descent;
    uint8_t  leading;
    uint8_t  max_width;
    uint8_t  row_bytes;
    char     name[16];
} cfnt_header_t;

typedef struct {
    uint8_t      used;
    uint8_t      src;         /* FONT_SRC_* */
    uint8_t      loaded;
    uint8_t      rom_ok;
    int16_t      rom_id;
    uint16_t     pad;
    char         filename[48];
    crisp_font_t font;
    uint8_t     *alloc_buf;
    uint32_t     alloc_bytes;
    uint32_t     last_use;
} font_slot_t;

static font_slot_t g_slots[FONT_MAX];
static int         g_slot_count;
static int         g_disk_scanned;
static uint32_t    g_cache_bytes;
static uint32_t    g_lru_tick;

static void copy_name(char dst[16], const char *src)
{
    int i;
    for (i = 0; i < 15 && src && src[i]; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

static void register_rom_slot(int id, const char *name, int16_t rom_id, uint16_t extra_flags)
{
    font_slot_t *s = &g_slots[id];
    rom_font_metrics_t m;

    kmemset(s, 0, sizeof(*s));
    s->used = 1;
    s->src = FONT_SRC_ROM;
    s->rom_id = rom_id;
    copy_name(s->font.name, name);
    s->font.first_char = ROM_FONT_FIRST;
    s->font.glyph_count = ROM_FONT_COUNT;
    s->font.flags = (uint16_t)(GFX_FONT_F_ROM | extra_flags);

    if (rom_probe_font(rom_id, &m)) {
        s->rom_ok = 1;
        s->font.height = m.height;
        s->font.ascent = m.ascent;
        s->font.descent = m.descent;
        s->font.leading = m.leading;
        s->font.max_width = m.max_width;
        s->font.row_bytes = m.row_bytes;
    } else {
        /* Fallback metrics if running without a matching ROM strike */
        s->rom_ok = 0;
        s->font.height = (uint8_t)CONSOLE_FONT_H;
        s->font.ascent = 11;
        s->font.descent = 3;
        s->font.leading = 1;
        s->font.max_width = (uint8_t)CONSOLE_FONT_W;
        s->font.row_bytes = 1;
    }
}

static bool load_rom_slot(font_slot_t *s)
{
    uint32_t adv_bytes;
    uint32_t adv_aligned;
    uint32_t bmp_bytes;
    uint32_t total;
    uint8_t *buf;

    if (!s->rom_ok)
        return false;
    adv_bytes = ROM_FONT_COUNT;
    adv_aligned = (adv_bytes + 1U) & ~1U;
    bmp_bytes = (uint32_t)ROM_FONT_COUNT * (uint32_t)s->font.height * (uint32_t)s->font.row_bytes;
    total = adv_aligned + bmp_bytes;
    buf = (uint8_t *)kmalloc_pid(total, 0);
    if (!buf)
        return false;
    if (!rom_load_font(s->rom_id, buf, buf + adv_aligned,
                       s->font.row_bytes, s->font.height)) {
        kfree(buf);
        s->rom_ok = 0;
        return false;
    }
    s->alloc_buf = buf;
    s->alloc_bytes = total;
    s->font.advance = buf;
    s->font.bitmap = buf + adv_aligned;
    s->loaded = 1;
    return true;
}

void font_init(void)
{
    font_slot_t *t;

    kmemset(g_slots, 0, sizeof(g_slots));
    g_slot_count = 5;
    g_disk_scanned = 0;
    g_cache_bytes = 0;
    g_lru_tick = 0;

    register_rom_slot(GFX_FONT_CHICAGO_12, "Chicago 12", ROM_FONT_CHICAGO_12, 0);
    register_rom_slot(GFX_FONT_GENEVA_9,   "Geneva 9",   ROM_FONT_GENEVA_9,   0);
    register_rom_slot(GFX_FONT_GENEVA_12,  "Geneva 12",  ROM_FONT_GENEVA_12,  0);
    register_rom_slot(GFX_FONT_MONACO_9,   "Monaco 9",   ROM_FONT_MONACO_9,   GFX_FONT_F_MONO);

    /* Built-in kernel Terminus 8x14 (pinned, zero allocation) */
    t = &g_slots[GFX_FONT_TERMINUS_14];
    kmemset(t, 0, sizeof(*t));
    t->used = 1;
    t->src = FONT_SRC_STATIC;
    t->loaded = 1;
    copy_name(t->font.name, "Terminus 8x14");
    t->font.flags = GFX_FONT_F_MONO;
    t->font.first_char = 32;
    t->font.glyph_count = 95;
    t->font.height = (uint8_t)CONSOLE_FONT_H;
    t->font.ascent = 11;
    t->font.descent = 3;
    t->font.leading = 1;
    t->font.max_width = (uint8_t)CONSOLE_FONT_W;
    t->font.row_bytes = 1;
    t->font.advance = NULL;
    t->font.bitmap = &font_terminus_8x14[0][0];

    /* Eagerly load core ROM UI fonts (Chicago 12 chrome, Geneva 9 body, Geneva 12 header) */
    (void)load_rom_slot(&g_slots[GFX_FONT_CHICAGO_12]);
    (void)load_rom_slot(&g_slots[GFX_FONT_GENEVA_9]);
    (void)load_rom_slot(&g_slots[GFX_FONT_GENEVA_12]);
}

static bool has_cfnt_ext(const char *name)
{
    size_t len = kstrlen(name);
    if (len < 6)
        return false;
    return kstrcmp(name + len - 5, ".cfnt") == 0;
}

static void build_font_path(char *out, size_t cap, const char *filename)
{
    static const char prefix[] = "/etc/fonts/";
    size_t i = 0, j = 0;
    while (prefix[i] && i + 1 < cap) {
        out[i] = prefix[i];
        i++;
    }
    while (filename[j] && i + 1 < cap) {
        out[i++] = filename[j++];
    }
    out[i] = '\0';
}

void font_scan_disk(void)
{
    uint32_t idx = 0;
    vfs_dirent_t batch[8];
    int got;

    if (g_disk_scanned)
        return;
    /* Wait until rootfs is mounted before caching scan result */
    if (!vfs_is_mounted("/"))
        return;
    g_disk_scanned = 1;

    while (g_slot_count < FONT_MAX &&
           (got = vfs_readdir_batch("/etc/fonts", idx, batch, 8)) > 0) {
        int bi;
        idx += (uint32_t)got;
        for (bi = 0; bi < got && g_slot_count < FONT_MAX; bi++) {
            vfs_dirent_t *de = &batch[bi];
            char path[VFS_MAX_PATH];
            cfnt_header_t hdr;
            int fd;
            int n;

            if (!S_ISREG(de->mode) || !has_cfnt_ext(de->name))
                continue;
            build_font_path(path, sizeof(path), de->name);
            fd = vfs_open(path, O_RDONLY);
            if (fd < 0)
                continue;
            n = vfs_read(fd, &hdr, (uint32_t)sizeof(hdr));
            vfs_close(fd);
            if (n != (int)sizeof(hdr))
                continue;
            if (hdr.magic[0] != 'C' || hdr.magic[1] != 'F' ||
                hdr.magic[2] != 'N' || hdr.magic[3] != 'T' ||
                hdr.version != 1)
                continue;
            if (hdr.glyph_count == 0 || hdr.height == 0 || hdr.height > 32 ||
                hdr.row_bytes == 0 || hdr.row_bytes > 3)
                continue;

            {
                font_slot_t *s = &g_slots[g_slot_count++];
                kmemset(s, 0, sizeof(*s));
                s->used = 1;
                s->src = FONT_SRC_DISK;
                kstrncpy(s->filename, de->name, sizeof(s->filename) - 1);
                s->filename[sizeof(s->filename) - 1] = '\0';
                copy_name(s->font.name, hdr.name);
                s->font.flags = (uint16_t)(hdr.flags | GFX_FONT_F_DISK);
                s->font.first_char = hdr.first_char;
                s->font.glyph_count = hdr.glyph_count;
                s->font.height = hdr.height;
                s->font.ascent = hdr.ascent;
                s->font.descent = hdr.descent;
                s->font.leading = hdr.leading;
                s->font.max_width = hdr.max_width;
                s->font.row_bytes = hdr.row_bytes;
            }
        }
    }
}

static void evict_disk_cache(uint32_t needed, int protect_a, int protect_b)
{
    while (g_cache_bytes + needed > FONT_CACHE_BUDGET) {
        int victim = -1;
        uint32_t best_tick = 0xFFFFFFFFUL;
        int i;

        for (i = 0; i < g_slot_count; i++) {
            font_slot_t *s = &g_slots[i];
            if (s->src != FONT_SRC_DISK || !s->loaded)
                continue;
            if (i == protect_a || i == protect_b)
                continue;
            if (s->last_use < best_tick) {
                best_tick = s->last_use;
                victim = i;
            }
        }
        if (victim < 0)
            break;
        kfree(g_slots[victim].alloc_buf);
        g_cache_bytes -= g_slots[victim].alloc_bytes;
        g_slots[victim].alloc_buf = NULL;
        g_slots[victim].alloc_bytes = 0;
        g_slots[victim].font.advance = NULL;
        g_slots[victim].font.bitmap = NULL;
        g_slots[victim].loaded = 0;
    }
}

static bool load_disk_slot(int id, int active_pin_id)
{
    font_slot_t *s = &g_slots[id];
    char path[VFS_MAX_PATH];
    uint32_t adv_bytes = s->font.glyph_count;
    uint32_t adv_aligned = (adv_bytes + 1U) & ~1U;
    uint32_t bmp_bytes = (uint32_t)s->font.glyph_count *
                         (uint32_t)s->font.height * (uint32_t)s->font.row_bytes;
    uint32_t total = adv_aligned + bmp_bytes;
    uint8_t *buf;
    int fd;
    int g1, g2;

    evict_disk_cache(total, id, active_pin_id);

    buf = (uint8_t *)kmalloc_pid(total, 0);
    if (!buf)
        return false;

    build_font_path(path, sizeof(path), s->filename);
    fd = vfs_open(path, O_RDONLY);
    if (fd < 0) {
        kfree(buf);
        return false;
    }
    if (vfs_lseek(fd, (int32_t)sizeof(cfnt_header_t), SEEK_SET) < 0) {
        vfs_close(fd);
        kfree(buf);
        return false;
    }
    g1 = vfs_read(fd, buf, adv_bytes);
    g2 = (g1 == (int)adv_bytes) ? vfs_read(fd, buf + adv_aligned, bmp_bytes) : -1;
    vfs_close(fd);
    if (g1 != (int)adv_bytes || g2 != (int)bmp_bytes) {
        kfree(buf);
        return false;
    }

    s->alloc_buf = buf;
    s->alloc_bytes = total;
    s->font.advance = buf;
    s->font.bitmap = buf + adv_aligned;
    s->loaded = 1;
    g_cache_bytes += total;
    return true;
}

int font_count(void)
{
    font_scan_disk();
    return g_slot_count;
}

int font_get_info(int id, gfx_font_info_t *out)
{
    const font_slot_t *s;

    font_scan_disk();
    if (!out || id < 0 || id >= g_slot_count)
        return -1;
    s = &g_slots[id];
    kmemset(out, 0, sizeof(*out));
    out->id = (uint16_t)id;
    out->flags = s->font.flags;
    out->height = s->font.height;
    out->ascent = s->font.ascent;
    out->descent = s->font.descent;
    out->leading = s->font.leading;
    out->max_width = s->font.max_width;
    out->row_bytes = s->font.row_bytes;
    copy_name(out->name, s->font.name);
    return 0;
}

static int ascii_tolower(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return c;
}

static int strcasecmp_k(const char *a, const char *b)
{
    while (*a && *b) {
        int d = ascii_tolower((unsigned char)*a) - ascii_tolower((unsigned char)*b);
        if (d != 0)
            return d;
        a++;
        b++;
    }
    return ascii_tolower((unsigned char)*a) - ascii_tolower((unsigned char)*b);
}

int font_find(const char *name)
{
    int i;
    font_scan_disk();
    if (!name || !name[0])
        return -1;
    for (i = 0; i < g_slot_count; i++) {
        if (strcasecmp_k(g_slots[i].font.name, name) == 0)
            return i;
    }
    return -1;
}

const crisp_font_t *font_acquire(int id, int active_pin_id)
{
    font_slot_t *s;

    if (id >= 5)
        font_scan_disk();
    if (id < 0 || id >= g_slot_count)
        id = GFX_FONT_CHICAGO_12;
    s = &g_slots[id];

    if (!s->loaded) {
        bool ok = false;
        if (s->src == FONT_SRC_ROM)
            ok = load_rom_slot(s);
        else if (s->src == FONT_SRC_DISK)
            ok = load_disk_slot(id, active_pin_id);
        if (!ok)
            return &g_slots[GFX_FONT_TERMINUS_14].font;
    }
    s->last_use = ++g_lru_tick;
    return &s->font;
}
