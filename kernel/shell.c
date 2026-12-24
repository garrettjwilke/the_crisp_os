/*
 * the crisp OS — interactive Unix shell with coreutils, redirection, and pipes
 *
 * Phase 1 built-in coreutils:
 *   ls, cd, pwd, cat, echo, mkdir, touch, rm, cp, mv, grep, wc, head, tail,
 *   stat, hexdump, df, mount, umount, uname, info, ticks, mem, clear, help, reboot
 *
 * Supports output redirection ('>' and '>>') and multi-stage pipelines ('|').
 * In Phase 2, these utilities will also run as standalone /bin processes via TRAP #0.
 */
#include <stdarg.h>
#include "crisp.h"
#include "vfs.h"
#include "blk.h"
#include "proc.h"
#include "env.h"
#include "kalloc.h"
#include "kstring.h"

#define LINE_MAX    160
#define MAX_ARGS    16
#define MAX_STAGES  4
#define PIPE_CAP    4096

/* I/O context for a single command in a pipeline */
typedef struct {
    const char *in_buf;
    uint32_t    in_len;
    char       *out_buf;      /* NULL = write to console or redir_fd */
    uint32_t    out_len;
    uint32_t    out_cap;
    int         redir_fd;     /* >= 0 = write to file */
} cmd_io_t;

static char g_pipe_a[PIPE_CAP];
static char g_pipe_b[PIPE_CAP];
static char g_file_buf[PIPE_CAP];

static const boot_info_t *g_bi;
static const fb_info_t   *g_fb;

/* ---- Output helpers that honor pipes & file redirection ---- */

static void io_putc(cmd_io_t *io, char c)
{
    if (io->out_buf) {
        if (io->out_len < io->out_cap)
            io->out_buf[io->out_len++] = c;
    } else if (io->redir_fd >= 0) {
        vfs_write(io->redir_fd, &c, 1);
    } else {
        kputc(c);
    }
}

static void io_write(cmd_io_t *io, const char *s, uint32_t len)
{
    if (io->out_buf) {
        uint32_t avail = io->out_cap - io->out_len;
        if (len > avail)
            len = avail;
        kmemcpy(io->out_buf + io->out_len, s, len);
        io->out_len += len;
    } else if (io->redir_fd >= 0) {
        vfs_write(io->redir_fd, s, len);
    } else {
        for (uint32_t i = 0; i < len; i++)
            kputc(s[i]);
    }
}

static void io_puts(cmd_io_t *io, const char *s)
{
    io_write(io, s, (uint32_t)kstrlen(s));
}

static void io_put_uint(cmd_io_t *io, uint32_t val, uint32_t base, int width, char pad)
{
    char buf[16];
    const char *digs = "0123456789abcdef";
    int n = 0;
    if (val == 0) {
        buf[n++] = '0';
    } else {
        while (val) {
            buf[n++] = digs[val % base];
            val /= base;
        }
    }
    while (n < width)
        buf[n++] = pad;
    while (n > 0)
        io_putc(io, buf[--n]);
}

static void io_printf(cmd_io_t *io, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            io_putc(io, *fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        switch (*fmt) {
        case 'c':
            io_putc(io, (char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            io_puts(io, s ? s : "(null)");
            break;
        }
        case 'u':
            io_put_uint(io, va_arg(ap, uint32_t), 10, width, pad);
            break;
        case 'x':
            io_put_uint(io, va_arg(ap, uint32_t), 16, width, pad);
            break;
        case '%':
            io_putc(io, '%');
            break;
        default:
            io_putc(io, *fmt);
            break;
        }
    }
    va_end(ap);
}

static uint32_t parse_uint(const char *s)
{
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10U + (uint32_t)(*s++ - '0');
    return v;
}

static uint32_t parse_hex(const char *s)
{
    uint32_t v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    while (*s) {
        char c = *s++;
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v |= (uint32_t)(c - 'A' + 10);
        else
            break;
    }
    return v;
}

/* Helper: load file into g_file_buf, or return io->in_buf if piped */
static const char *get_input_data(cmd_io_t *io, const char *path, uint32_t *out_len)
{
    if (!path) {
        *out_len = io->in_len;
        return io->in_buf;
    }
    int fd = vfs_open(path, O_RDONLY);
    if (fd < 0) {
        io_printf(io, "cannot open: %s\n", path);
        *out_len = 0;
        return NULL;
    }
    int n = vfs_read(fd, g_file_buf, PIPE_CAP);
    vfs_close(fd);
    if (n < 0)
        n = 0;
    *out_len = (uint32_t)n;
    return g_file_buf;
}

/* ---- Coreutil implementations ---- */

static void cmd_ls(cmd_io_t *io, int argc, char **argv)
{
    bool long_fmt = false;
    bool show_all = false;
    const char *path = vfs_getcwd();

    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') {
            for (const char *f = argv[i] + 1; *f; f++) {
                if (*f == 'l') long_fmt = true;
                if (*f == 'a') show_all = true;
            }
        } else {
            path = argv[i];
        }
    }

    vfs_dirent_t ent;
    uint32_t idx = 0;
    int shown = 0;
    while (vfs_readdir(path, idx++, &ent) == 0) {
        if (!show_all && ent.name[0] == '.')
            continue;
        if (long_fmt) {
            char t = S_ISDIR(ent.mode) ? 'd'
                   : S_ISCHR(ent.mode) ? 'c'
                   : S_ISBLK(ent.mode) ? 'b' : '-';
            io_printf(io, "%c %5u  %s%s\n", t, ent.size, ent.name,
                      S_ISDIR(ent.mode) ? "/" : "");
        } else {
            io_printf(io, "%s%s  ", ent.name, S_ISDIR(ent.mode) ? "/" : "");
        }
        shown++;
    }
    if (!long_fmt && shown > 0)
        io_putc(io, '\n');
}

static void cmd_cat(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        if (io->in_buf)
            io_write(io, io->in_buf, io->in_len);
        return;
    }
    for (int i = 1; i < argc; i++) {
        int fd = vfs_open(argv[i], O_RDONLY);
        if (fd < 0) {
            io_printf(io, "cat: %s: not found\n", argv[i]);
            continue;
        }
        char chunk[256];
        int n;
        while ((n = vfs_read(fd, chunk, sizeof(chunk))) > 0)
            io_write(io, chunk, (uint32_t)n);
        vfs_close(fd);
    }
}

static void cmd_echo(cmd_io_t *io, int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (i > 1)
            io_putc(io, ' ');
        io_puts(io, argv[i]);
    }
    io_putc(io, '\n');
}

static void cmd_cp(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 3) {
        io_puts(io, "usage: cp <src> <dst>\n");
        return;
    }
    int src = vfs_open(argv[1], O_RDONLY);
    if (src < 0) {
        io_printf(io, "cp: cannot open %s\n", argv[1]);
        return;
    }
    int dst = vfs_open(argv[2], O_WRONLY | O_CREAT | O_TRUNC);
    if (dst < 0) {
        vfs_close(src);
        io_printf(io, "cp: cannot create %s\n", argv[2]);
        return;
    }
    char chunk[256];
    int n;
    while ((n = vfs_read(src, chunk, sizeof(chunk))) > 0)
        vfs_write(dst, chunk, (uint32_t)n);
    vfs_close(src);
    vfs_close(dst);
}

static void cmd_mv(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 3) {
        io_puts(io, "usage: mv <src> <dst>\n");
        return;
    }
    cmd_cp(io, argc, argv);
    if (vfs_unlink(argv[1]) != 0)
        io_printf(io, "mv: failed to remove %s\n", argv[1]);
}

static void cmd_grep(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        io_puts(io, "usage: grep <pattern> [file]\n");
        return;
    }
    const char *pat = argv[1];
    uint32_t len = 0;
    const char *data = get_input_data(io, argc >= 3 ? argv[2] : NULL, &len);
    if (!data)
        return;

    uint32_t pos = 0;
    while (pos < len) {
        uint32_t start = pos;
        while (pos < len && data[pos] != '\n')
            pos++;
        uint32_t llen = pos - start;
        char line[160];
        uint32_t copy = llen < sizeof(line) - 1 ? llen : sizeof(line) - 1;
        kmemcpy(line, data + start, copy);
        line[copy] = '\0';
        if (kstrstr(line, pat)) {
            io_write(io, data + start, llen);
            io_putc(io, '\n');
        }
        if (pos < len && data[pos] == '\n')
            pos++;
    }
}

static void cmd_wc(cmd_io_t *io, int argc, char **argv)
{
    uint32_t len = 0;
    const char *data = get_input_data(io, argc >= 2 ? argv[1] : NULL, &len);
    if (!data)
        return;

    uint32_t lines = 0, words = 0;
    bool in_word = false;
    for (uint32_t i = 0; i < len; i++) {
        char c = data[i];
        if (c == '\n')
            lines++;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            words++;
        }
    }
    io_printf(io, "%6u %6u %6u%s%s\n", lines, words, len,
              argc >= 2 ? " " : "", argc >= 2 ? argv[1] : "");
}

static void cmd_head(cmd_io_t *io, int argc, char **argv)
{
    uint32_t max_lines = 10;
    const char *file = NULL;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '9')
            max_lines = parse_uint(argv[1]);
        else
            file = argv[1];
    } else if (argc >= 3) {
        max_lines = parse_uint(argv[1]);
        file = argv[2];
    }

    uint32_t len = 0;
    const char *data = get_input_data(io, file, &len);
    if (!data)
        return;

    uint32_t lines = 0;
    for (uint32_t i = 0; i < len && lines < max_lines; i++) {
        io_putc(io, data[i]);
        if (data[i] == '\n')
            lines++;
    }
}

static void cmd_tail(cmd_io_t *io, int argc, char **argv)
{
    uint32_t want_lines = 10;
    const char *file = NULL;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '9')
            want_lines = parse_uint(argv[1]);
        else
            file = argv[1];
    } else if (argc >= 3) {
        want_lines = parse_uint(argv[1]);
        file = argv[2];
    }

    uint32_t len = 0;
    const char *data = get_input_data(io, file, &len);
    if (!data || len == 0)
        return;

    uint32_t count = 0;
    uint32_t pos = len;
    if (pos > 0 && data[pos - 1] == '\n')
        pos--;
    while (pos > 0) {
        if (data[pos - 1] == '\n') {
            if (++count >= want_lines)
                break;
        }
        pos--;
    }
    io_write(io, data + pos, len - pos);
}

static void cmd_stat(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        io_puts(io, "usage: stat <path>\n");
        return;
    }
    vfs_stat_t st;
    if (vfs_stat(argv[1], &st) != 0) {
        io_printf(io, "stat: %s: not found\n", argv[1]);
        return;
    }
    io_printf(io, "  file:  %s\n", argv[1]);
    io_printf(io, "  inode: %u  mode: 0x%04x  links: %u\n", st.ino, st.mode, st.links);
    io_printf(io, "  size:  %u bytes\n", st.size);
}

static void cmd_hexdump(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        io_puts(io, "usage: hexdump <file> [bytes]\n");
        return;
    }
    uint32_t limit = (argc >= 3) ? parse_uint(argv[2]) : 128U;
    uint32_t len = 0;
    const char *data = get_input_data(io, argv[1], &len);
    if (!data)
        return;
    if (len > limit)
        len = limit;

    for (uint32_t off = 0; off < len; off += 16) {
        io_printf(io, "%04x: ", off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len)
                io_printf(io, "%02x ", (uint8_t)data[off + i]);
            else
                io_puts(io, "   ");
        }
        io_putc(io, ' ');
        for (uint32_t i = 0; i < 16 && off + i < len; i++) {
            uint8_t b = (uint8_t)data[off + i];
            io_putc(io, (b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        io_putc(io, '\n');
    }
}

static void cmd_df(cmd_io_t *io)
{
    io_puts(io, "Filesystem    Mounted on    Total KB   Free KB\n");
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        const vfs_mount_t *m = vfs_get_mount(i);
        if (!m)
            continue;
        vfs_statfs_t sf;
        if (vfs_statfs(m->path, &sf) == 0) {
            io_printf(io, "%s  %s  %u KB  %u KB\n",
                      sf.fs_name, m->path,
                      sf.total_blocks >> 1, sf.free_blocks >> 1);
        }
    }
}

static void cmd_mount(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 3) {
        for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (!m)
                continue;
            io_printf(io, "%s on %s type %s\n",
                      m->dev ? m->dev->name : "none",
                      m->path,
                      m->ops ? m->ops->name : "?");
        }
        return;
    }
    const char *fstype = (argc >= 4) ? argv[3] : NULL;
    if (vfs_mount(argv[1], argv[2], fstype) != 0)
        io_printf(io, "mount: failed to mount %s on %s\n", argv[1], argv[2]);
    else
        io_printf(io, "mounted %s on %s\n", argv[1], argv[2]);
}

static void cmd_info(cmd_io_t *io)
{
    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t free_bytes = (uint32_t)(g_bi->scrn_base - (uint32_t)(uintptr_t)_kernel_end);
    const char *model = (g_bi->rom_version == MAC_ROM_VER_PLUS) ? "Macintosh Plus"
                      : (g_bi->rom_version == MAC_ROM_VER_SE)   ? "Macintosh SE / Classic"
                                                                : "Macintosh 68k";

    io_printf(io, "the crisp OS %s (the crisp kernel)\n", CRISP_VERSION);
    io_printf(io, "  machine:   %s (ROM 0x%04x)\n", model, g_bi->rom_version);
    io_printf(io, "  ram total: %u KB\n", g_bi->memtop >> 10);
    io_printf(io, "  kernel:    %u bytes\n", kbytes);
    io_printf(io, "  free ram:  %u KB (~%u.%u MB)\n",
              free_bytes >> 10, free_bytes >> 20,
              ((free_bytes & 0xFFFFFU) * 10U) >> 20);
    io_printf(io, "  display:   %ux%u 1-bit\n", g_fb->width, g_fb->height);
    io_printf(io, "  uptime:    %u s (%u VBL ticks)\n", via_get_seconds(), via_get_ticks());
}

static void cmd_mem(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        io_puts(io, "usage: mem <hexaddr> [len]\n");
        return;
    }
    uint32_t addr = parse_hex(argv[1]);
    uint32_t len = (argc >= 3) ? parse_hex(argv[2]) : 64U;
    if (len == 0 || len > 512)
        len = 64;

    for (uint32_t off = 0; off < len; off += 16) {
        io_printf(io, "%08x: ", addr + off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len)
                io_printf(io, "%02x ", MMIO8(addr + off + i));
            else
                io_puts(io, "   ");
        }
        io_putc(io, ' ');
        for (uint32_t i = 0; i < 16 && off + i < len; i++) {
            uint8_t b = MMIO8(addr + off + i);
            io_putc(io, (b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        io_putc(io, '\n');
    }
}

static void run_single(char *stage, cmd_io_t *io)
{
    /* Parse optional '>' or '>>' redirection */
    char *redir_path = NULL;
    bool append = false;
    char *gt = kstrchr(stage, '>');
    if (gt) {
        *gt++ = '\0';
        if (*gt == '>') {
            append = true;
            gt++;
        }
        while (*gt == ' ')
            gt++;
        if (*gt) {
            redir_path = gt;
            char *end = redir_path;
            while (*end && *end != ' ')
                end++;
            *end = '\0';
        }
    }

    /* Tokenize argv */
    char *argv[MAX_ARGS];
    int argc = 0;
    char *p = stage;
    while (*p && argc < MAX_ARGS) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"')
                p++;
            if (*p == '"')
                *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t')
                p++;
            if (*p)
                *p++ = '\0';
        }
    }
    if (argc == 0)
        return;

    if (redir_path && !io->out_buf) {
        int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
        io->redir_fd = vfs_open(redir_path, flags);
        if (io->redir_fd < 0) {
            kprintf("cannot open for write: %s\n", redir_path);
            return;
        }
    }

    const char *c = argv[0];
    if (kstrcmp(c, "help") == 0) {
        io_puts(io, "the crisp OS commands (supports |, >, >>):\n");
        io_puts(io, "  files:  ls [-la], cd, pwd, cat, echo, mkdir, touch, rm, cp, mv\n");
        io_puts(io, "  text:   grep <pat> [f], wc [f], head [n] [f], tail [n] [f]\n");
        io_puts(io, "  disk:   stat <p>, hexdump <f>, df, mount, umount\n");
        io_puts(io, "  system: uname, info, ticks, mem <hex>, clear, reboot\n");
    } else if (kstrcmp(c, "ls") == 0) {
        cmd_ls(io, argc, argv);
    } else if (kstrcmp(c, "cd") == 0) {
        const char *target = (argc >= 2) ? argv[1] : env_get("HOME");
        if (!target) target = "/";
        if (vfs_chdir(target) != 0)
            io_printf(io, "cd: %s: no such directory\n", target);
    } else if (kstrcmp(c, "env") == 0) {
        char k[ENV_KEY_MAX], v[ENV_VAL_MAX];
        for (int i = 0; env_at(i, k, sizeof(k), v, sizeof(v)) == 0; i++)
            io_printf(io, "%s=%s\n", k, v);
    } else if (kstrcmp(c, "export") == 0) {
        for (int i = 1; i < argc; i++) {
            char *eq = kstrchr(argv[i], '=');
            if (eq) {
                *eq = '\0';
                env_set(argv[i], eq + 1);
            }
        }
    } else if (kstrcmp(c, "unset") == 0) {
        for (int i = 1; i < argc; i++)
            env_unset(argv[i]);
    } else if (kstrcmp(c, "pwd") == 0) {
        io_printf(io, "%s\n", vfs_getcwd());
    } else if (kstrcmp(c, "cat") == 0) {
        cmd_cat(io, argc, argv);
    } else if (kstrcmp(c, "echo") == 0) {
        cmd_echo(io, argc, argv);
    } else if (kstrcmp(c, "mkdir") == 0) {
        if (argc < 2 || vfs_mkdir(argv[1]) != 0)
            io_puts(io, "mkdir: failed\n");
    } else if (kstrcmp(c, "touch") == 0) {
        if (argc >= 2) {
            int fd = vfs_open(argv[1], O_WRONLY | O_CREAT);
            if (fd >= 0) vfs_close(fd);
            else io_printf(io, "touch: cannot create %s\n", argv[1]);
        }
    } else if (kstrcmp(c, "rm") == 0) {
        if (argc < 2 || vfs_unlink(argv[1]) != 0)
            io_puts(io, "rm: failed\n");
    } else if (kstrcmp(c, "cp") == 0) {
        cmd_cp(io, argc, argv);
    } else if (kstrcmp(c, "mv") == 0) {
        cmd_mv(io, argc, argv);
    } else if (kstrcmp(c, "grep") == 0) {
        cmd_grep(io, argc, argv);
    } else if (kstrcmp(c, "wc") == 0) {
        cmd_wc(io, argc, argv);
    } else if (kstrcmp(c, "head") == 0) {
        cmd_head(io, argc, argv);
    } else if (kstrcmp(c, "tail") == 0) {
        cmd_tail(io, argc, argv);
    } else if (kstrcmp(c, "stat") == 0) {
        cmd_stat(io, argc, argv);
    } else if (kstrcmp(c, "hexdump") == 0) {
        cmd_hexdump(io, argc, argv);
    } else if (kstrcmp(c, "df") == 0) {
        cmd_df(io);
    } else if (kstrcmp(c, "mount") == 0) {
        cmd_mount(io, argc, argv);
    } else if (kstrcmp(c, "umount") == 0) {
        if (argc < 2 || vfs_umount(argv[1]) != 0)
            io_puts(io, "umount: failed\n");
    } else if (kstrcmp(c, "uname") == 0) {
        io_printf(io, "the crisp %s m68k macintosh\n", CRISP_VERSION);
    } else if (kstrcmp(c, "info") == 0) {
        cmd_info(io);
    } else if (kstrcmp(c, "ticks") == 0) {
        io_printf(io, "vbl_ticks=%u  seconds=%u\n", via_get_ticks(), via_get_seconds());
    } else if (kstrcmp(c, "mem") == 0) {
        cmd_mem(io, argc, argv);
    } else if (kstrcmp(c, "clear") == 0) {
        fb_console_clear();
    } else if (kstrcmp(c, "ps") == 0) {
        static const char *st_names[] = { "UNUSED", "RUNNABLE", "RUNNING", "SLEEP", "ZOMBIE" };
        io_puts(io, "  PID  PPID  STATE     MEM(KB)  NAME\n");
        for (int i = 0; i < PROC_MAX; i++) {
            proc_t *pr = proc_get(i);
            if (!pr || pr->state == PROC_UNUSED)
                continue;
            io_printf(io, "%5u %5u  %s  %7u  %s\n",
                      pr->pid, pr->ppid, st_names[pr->state],
                      (pr->image_size + pr->stack_size) >> 10, pr->name);
        }
    } else if (kstrcmp(c, "reboot") == 0) {
        kputs("rebooting...\n");
        irq_disable();
        __asm__ __volatile__("reset; movea.l 0x00400004,%%a0; jmp (%%a0)" ::: "a0");
    } else {
        /* Try executing as a standalone CRX1 binary via PATH (or direct path) */
        char bin_path[VFS_MAX_PATH];
        int rc = -1;
        if (kstrchr(c, '/')) {
            kstrncpy(bin_path, c, sizeof(bin_path) - 1);
            bin_path[sizeof(bin_path) - 1] = '\0';
            rc = proc_spawn(bin_path, argc, argv, true);
        } else {
            const char *path_env = env_get("PATH");
            if (!path_env) path_env = "/bin";
            const char *pp = path_env;
            while (*pp) {
                const char *sep = kstrchr(pp, ':');
                size_t dlen = sep ? (size_t)(sep - pp) : kstrlen(pp);
                if (dlen > 0 && dlen + 1 + kstrlen(c) < sizeof(bin_path)) {
                    kmemcpy(bin_path, pp, dlen);
                    bin_path[dlen] = '/';
                    kstrcpy(bin_path + dlen + 1, c);
                    vfs_stat_t st;
                    if (vfs_stat(bin_path, &st) == 0 && S_ISREG(st.mode)) {
                        rc = proc_spawn(bin_path, argc, argv, true);
                        break;
                    }
                }
                if (!sep) break;
                pp = sep + 1;
            }
        }
        if (rc == -1)
            io_printf(io, "the crisp: %s: command not found\n", c);
        else if (rc < -1)
            io_printf(io, "the crisp: %s: exec error (%d)\n", bin_path, rc);
    }

    if (io->redir_fd >= 0) {
        vfs_close(io->redir_fd);
        io->redir_fd = -1;
    }
}

static void expand_vars(const char *in, char *out, size_t cap)
{
    size_t pos = 0;
    while (*in && pos + 1 < cap) {
        if (*in == '$') {
            in++;
            char name[ENV_KEY_MAX];
            size_t n = 0;
            bool braced = (*in == '{');
            if (braced) in++;
            while (*in && n + 1 < sizeof(name) &&
                   ((*in >= 'A' && *in <= 'Z') || (*in >= 'a' && *in <= 'z') ||
                    (*in >= '0' && *in <= '9') || *in == '_')) {
                name[n++] = *in++;
            }
            if (braced && *in == '}') in++;
            name[n] = '\0';
            const char *val = env_get(name);
            if (val) {
                while (*val && pos + 1 < cap)
                    out[pos++] = *val++;
            }
        } else {
            out[pos++] = *in++;
        }
    }
    out[pos] = '\0';
}

static void execute_line(char *raw_line)
{
    static char line[LINE_MAX * 2];
    expand_vars(raw_line, line, sizeof(line));

    /* Strip comments starting with '#' */
    char *hash = kstrchr(line, '#');
    if (hash && (hash == line || hash[-1] == ' '))
        *hash = '\0';

    /* Split by '|' into pipeline stages */
    char *stages[MAX_STAGES];
    int nstages = 0;
    char *p = line;
    while (nstages < MAX_STAGES) {
        stages[nstages++] = p;
        char *bar = kstrchr(p, '|');
        if (!bar)
            break;
        *bar = '\0';
        p = bar + 1;
    }

    const char *prev_buf = NULL;
    uint32_t    prev_len = 0;

    for (int i = 0; i < nstages; i++) {
        cmd_io_t io;
        io.in_buf   = prev_buf;
        io.in_len   = prev_len;
        io.redir_fd = -1;
        if (i + 1 < nstages) {
            io.out_buf = (i & 1) ? g_pipe_b : g_pipe_a;
            io.out_len = 0;
            io.out_cap = PIPE_CAP;
        } else {
            io.out_buf = NULL;
            io.out_len = 0;
            io.out_cap = 0;
        }

        run_single(stages[i], &io);

        prev_buf = io.out_buf;
        prev_len = io.out_len;
    }
}

static void read_line(char *buf, size_t max_len)
{
    size_t len = 0;
    fb_console_set_cursor(true);

    for (;;) {
        char c = kbd_getc();
        if (c == '\r' || c == '\n') {
            fb_console_set_cursor(false);
            kputc('\n');
            buf[len] = '\0';
            return;
        }
        if (c == '\b' || c == 0x7F) {
            if (len > 0) {
                len--;
                kputc('\b');
            }
        } else if (c == 0x15) {
            while (len > 0) {
                len--;
                kputc('\b');
            }
        } else if (c >= 0x20 && c <= 0x7E && len + 1 < max_len) {
            buf[len++] = c;
            kputc(c);
        }
    }
}

void shell_run(const boot_info_t *bi, const fb_info_t *fb)
{
    g_bi = bi;
    g_fb = fb;

    char line[LINE_MAX];
    for (;;) {
        kprintf("the crisp:%s# ", vfs_getcwd());
        read_line(line, sizeof(line));
        execute_line(line);
    }
}
