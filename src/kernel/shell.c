/*
 * the crisp OS — interactive POSIX-style shell & TTY line editor
 *
 * Features:
 *   - Readline-style editing: Left/Right cursor, Up/Down history (16 entries),
 *     Tab completion (builtins, $PATH commands, filenames), Ctrl-A/E/K/U/W/L/C
 *   - Quoting & variables: 'literal', "expanded $VAR ${VAR} $?", \escape,
 *     bare KEY=VALUE assignments (e.g. PATH=/test:$PATH), export, unset, env
 *   - Control & I/O: ';', '&&', '||', '|', '>', '>>', '<', globbing (*, ?),
 *     test / [, source / ., and stdio hooking for standalone /bin executables
 */
#include <stdarg.h>
#include "crisp.h"
#include "vfs.h"
#include "blk.h"
#include "proc.h"
#include "env.h"
#include "kalloc.h"
#include "radius.h"
#include "kstring.h"

#define LINE_MAX    160
#define MAX_ARGS    32
#define MAX_STAGES  4
#define PIPE_CAP    4096
#define HIST_MAX    16

typedef struct {
    const char *in_buf;
    uint32_t    in_len;
    char       *out_buf;
    uint32_t    out_len;
    uint32_t    out_cap;
    int         redir_fd;
} cmd_io_t;

static char g_pipe_a[PIPE_CAP];
static char g_pipe_b[PIPE_CAP];
static char g_file_buf[PIPE_CAP];
static char g_in_redir_buf[PIPE_CAP];

static char g_hist[HIST_MAX][LINE_MAX];
static int  g_hist_count;
static int  g_last_status;

static const boot_info_t *g_bi;
static const fb_info_t   *g_fb;

static void execute_line(const char *raw_line);

/* ---- Builtin name list for Tab completion ---- */
static const char *const g_builtins[] = {
    "cat", "cd", "clear", "cp", "df", "echo", "env", "export", "grep",
    "head", "help", "hexdump", "info", "kill", "ls", "mem", "mkdir", "mount",
    "mv", "ps", "pwd", "reboot", "rm", "source", "stat", "tail", "test",
    "theme", "ticks", "touch", "umount", "uname", "unset", "wc", NULL
};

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
        case 'd': {
            int32_t v = va_arg(ap, int32_t);
            if (v < 0) {
                io_putc(io, '-');
                io_put_uint(io, (uint32_t)(-v), 10, width > 0 ? width - 1 : 0, pad);
            } else {
                io_put_uint(io, (uint32_t)v, 10, width, pad);
            }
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
        if (c >= '0' && c <= '9')      v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else break;
    }
    return v;
}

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

/* Simple wildcard glob matcher (* and ?) */
static bool glob_match(const char *pat, const char *str)
{
    while (*pat) {
        if (*pat == '*') {
            while (*pat == '*') pat++;
            if (!*pat) return true;
            while (*str) {
                if (glob_match(pat, str)) return true;
                str++;
            }
            return false;
        } else if (*pat == '?' || *pat == *str) {
            if (!*str) return false;
            pat++;
            str++;
        } else {
            return false;
        }
    }
    return *str == '\0';
}

/* ---- Coreutil implementations ---- */

static int cmd_ls(cmd_io_t *io, int argc, char **argv)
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

    vfs_stat_t st;
    if (vfs_stat(path, &st) == 0 && !S_ISDIR(st.mode)) {
        if (long_fmt)
            io_printf(io, "- %5u  %s\n", st.size, path);
        else
            io_printf(io, "%s\n", path);
        return 0;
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
    return 0;
}

static int cmd_cat(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        if (io->in_buf)
            io_write(io, io->in_buf, io->in_len);
        return 0;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        int fd = vfs_open(argv[i], O_RDONLY);
        if (fd < 0) {
            io_printf(io, "cat: %s: not found\n", argv[i]);
            rc = 1;
            continue;
        }
        char chunk[256];
        int n;
        while ((n = vfs_read(fd, chunk, sizeof(chunk))) > 0)
            io_write(io, chunk, (uint32_t)n);
        vfs_close(fd);
    }
    return rc;
}

static int cmd_echo(cmd_io_t *io, int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (i > 1) io_putc(io, ' ');
        io_puts(io, argv[i]);
    }
    io_putc(io, '\n');
    return 0;
}

static int cmd_cp(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 3) {
        io_puts(io, "usage: cp <src> <dst>\n");
        return 1;
    }
    int src = vfs_open(argv[1], O_RDONLY);
    if (src < 0) {
        io_printf(io, "cp: cannot open %s\n", argv[1]);
        return 1;
    }
    int dst = vfs_open(argv[2], O_WRONLY | O_CREAT | O_TRUNC);
    if (dst < 0) {
        vfs_close(src);
        io_printf(io, "cp: cannot create %s\n", argv[2]);
        return 1;
    }
    char chunk[256];
    int n;
    while ((n = vfs_read(src, chunk, sizeof(chunk))) > 0)
        vfs_write(dst, chunk, (uint32_t)n);
    vfs_close(src);
    vfs_close(dst);
    return 0;
}

static int cmd_mv(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 3) {
        io_puts(io, "usage: mv <src> <dst>\n");
        return 1;
    }
    if (cmd_cp(io, argc, argv) != 0)
        return 1;
    if (vfs_unlink(argv[1]) != 0) {
        io_printf(io, "mv: failed to remove %s\n", argv[1]);
        return 1;
    }
    return 0;
}

static int cmd_grep(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) {
        io_puts(io, "usage: grep <pattern> [file]\n");
        return 1;
    }
    const char *pat = argv[1];
    uint32_t len = 0;
    const char *data = get_input_data(io, argc >= 3 ? argv[2] : NULL, &len);
    if (!data)
        return 1;

    int matched = 0;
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
            matched = 1;
        }
        if (pos < len && data[pos] == '\n')
            pos++;
    }
    return matched ? 0 : 1;
}

static int cmd_wc(cmd_io_t *io, int argc, char **argv)
{
    uint32_t len = 0;
    const char *data = get_input_data(io, argc >= 2 ? argv[1] : NULL, &len);
    if (!data)
        return 1;

    uint32_t lines = 0, words = 0;
    bool in_word = false;
    for (uint32_t i = 0; i < len; i++) {
        char c = data[i];
        if (c == '\n') lines++;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            words++;
        }
    }
    io_printf(io, "%6u %6u %6u%s%s\n", lines, words, len,
              argc >= 2 ? " " : "", argc >= 2 ? argv[1] : "");
    return 0;
}

static int cmd_head(cmd_io_t *io, int argc, char **argv)
{
    uint32_t max_lines = 10;
    const char *file = NULL;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '9') max_lines = parse_uint(argv[1]);
        else file = argv[1];
    } else if (argc >= 3) {
        max_lines = parse_uint(argv[1]);
        file = argv[2];
    }

    uint32_t len = 0;
    const char *data = get_input_data(io, file, &len);
    if (!data) return 1;

    uint32_t lines = 0;
    for (uint32_t i = 0; i < len && lines < max_lines; i++) {
        io_putc(io, data[i]);
        if (data[i] == '\n') lines++;
    }
    return 0;
}

static int cmd_tail(cmd_io_t *io, int argc, char **argv)
{
    uint32_t want_lines = 10;
    const char *file = NULL;
    if (argc == 2) {
        if (argv[1][0] >= '0' && argv[1][0] <= '9') want_lines = parse_uint(argv[1]);
        else file = argv[1];
    } else if (argc >= 3) {
        want_lines = parse_uint(argv[1]);
        file = argv[2];
    }

    uint32_t len = 0;
    const char *data = get_input_data(io, file, &len);
    if (!data || len == 0) return 1;

    uint32_t count = 0, pos = len;
    if (pos > 0 && data[pos - 1] == '\n') pos--;
    while (pos > 0) {
        if (data[pos - 1] == '\n' && ++count >= want_lines)
            break;
        pos--;
    }
    io_write(io, data + pos, len - pos);
    return 0;
}

static int cmd_stat(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) { io_puts(io, "usage: stat <path>\n"); return 1; }
    vfs_stat_t st;
    if (vfs_stat(argv[1], &st) != 0) {
        io_printf(io, "stat: %s: not found\n", argv[1]);
        return 1;
    }
    io_printf(io, "  file:  %s\n", argv[1]);
    io_printf(io, "  inode: %u  mode: 0x%04x  links: %u\n", st.ino, st.mode, st.links);
    io_printf(io, "  size:  %u bytes\n", st.size);
    return 0;
}

static int cmd_hexdump(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) { io_puts(io, "usage: hexdump <file> [bytes]\n"); return 1; }
    uint32_t limit = (argc >= 3) ? parse_uint(argv[2]) : 128U;
    uint32_t len = 0;
    const char *data = get_input_data(io, argv[1], &len);
    if (!data) return 1;
    if (len > limit) len = limit;

    for (uint32_t off = 0; off < len; off += 16) {
        io_printf(io, "%04x: ", off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len) io_printf(io, "%02x ", (uint8_t)data[off + i]);
            else io_puts(io, "   ");
        }
        io_putc(io, ' ');
        for (uint32_t i = 0; i < 16 && off + i < len; i++) {
            uint8_t b = (uint8_t)data[off + i];
            io_putc(io, (b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        io_putc(io, '\n');
    }
    return 0;
}

static int cmd_df(cmd_io_t *io)
{
    io_puts(io, "Filesystem    Mounted on    Total KB   Free KB\n");
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        const vfs_mount_t *m = vfs_get_mount(i);
        if (!m) continue;
        vfs_statfs_t sf;
        if (vfs_statfs(m->path, &sf) == 0) {
            io_printf(io, "%s  %s  %u KB  %u KB\n",
                      sf.fs_name, m->path,
                      sf.total_blocks >> 1, sf.free_blocks >> 1);
        }
    }
    return 0;
}

static int cmd_mount(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 3) {
        for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (!m) continue;
            io_printf(io, "%s on %s type %s\n",
                      m->dev ? m->dev->name : "none",
                      m->path,
                      m->ops ? m->ops->name : "?");
        }
        return 0;
    }
    const char *fstype = (argc >= 4) ? argv[3] : NULL;
    if (vfs_mount(argv[1], argv[2], fstype) != 0) {
        io_printf(io, "mount: failed to mount %s on %s\n", argv[1], argv[2]);
        return 1;
    }
    io_printf(io, "mounted %s on %s\n", argv[1], argv[2]);
    return 0;
}

static int cmd_test(int argc, char **argv)
{
    int end = argc;
    if (kstrcmp(argv[0], "[") == 0 && end > 1 && kstrcmp(argv[end - 1], "]") == 0)
        end--;
    int n = end - 1;
    if (n <= 0) return 1;
    if (n == 1) return argv[1][0] ? 0 : 1;
    if (n == 2) {
        vfs_stat_t st;
        if (kstrcmp(argv[1], "-f") == 0) return (vfs_stat(argv[2], &st) == 0 && S_ISREG(st.mode)) ? 0 : 1;
        if (kstrcmp(argv[1], "-d") == 0) return (vfs_stat(argv[2], &st) == 0 && S_ISDIR(st.mode)) ? 0 : 1;
        if (kstrcmp(argv[1], "-e") == 0) return (vfs_stat(argv[2], &st) == 0) ? 0 : 1;
        if (kstrcmp(argv[1], "-z") == 0) return argv[2][0] == '\0' ? 0 : 1;
        if (kstrcmp(argv[1], "-n") == 0) return argv[2][0] != '\0' ? 0 : 1;
    }
    if (n == 3) {
        if (kstrcmp(argv[2], "=") == 0 || kstrcmp(argv[2], "==") == 0)
            return kstrcmp(argv[1], argv[3]) == 0 ? 0 : 1;
        if (kstrcmp(argv[2], "!=") == 0)
            return kstrcmp(argv[1], argv[3]) != 0 ? 0 : 1;
    }
    return 1;
}

static int cmd_source(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) { io_puts(io, "usage: source <script>\n"); return 1; }
    int fd = vfs_open(argv[1], O_RDONLY);
    if (fd < 0) {
        io_printf(io, "source: cannot open %s\n", argv[1]);
        return 1;
    }
    char script[2048];
    int n = vfs_read(fd, script, sizeof(script) - 1);
    vfs_close(fd);
    if (n <= 0) return 0;
    script[n] = '\0';

    char *p = script;
    while (*p) {
        char *nl = kstrchr(p, '\n');
        if (nl) *nl = '\0';
        size_t len = kstrlen(p);
        if (len > 0 && p[len - 1] == '\r') p[len - 1] = '\0';
        execute_line(p);
        if (!nl) break;
        p = nl + 1;
    }
    return g_last_status;
}

static int cmd_info(cmd_io_t *io)
{
    uint32_t kbytes = (uint32_t)(_kernel_end - _kernel_start);
    uint32_t free_bytes = (uint32_t)(g_bi->scrn_base - (uint32_t)(uintptr_t)_kernel_end);
    const char *model = (g_bi->rom_version == MAC_ROM_VER_PLUS) ? "Macintosh Plus"
                      : (g_bi->rom_version == MAC_ROM_VER_SE)   ? "Macintosh SE / Classic"
                                                                : "Macintosh 68k";
    io_printf(io, "the crisp OS %s (the crisp kernel)\n", CRISP_VERSION);
    io_printf(io, "  machine:   %s (ROM 0x%04x)\n", model, g_bi->rom_version);
    if (arch_is_68020()) {
        io_printf(io, "  cpu:       MC68020 (I-cache ON, FPU: %s)\n",
                  radius_has_fpu() ? "MC68881" : "none");
        if (radius_is_present()) {
            io_printf(io, "  accel:     %s (ROM %s, 32KB SRAM %s)\n",
                      radius_board_name(), radius_rom_date(),
                      radius_sram_active() ? "ON" : "OFF");
        }
    } else {
        io_puts(io, "  cpu:       MC68000 (7.83 MHz)\n");
    }
    io_printf(io, "  ram total: %u KB\n", g_bi->memtop >> 10);
    io_printf(io, "  kernel:    %u bytes\n", kbytes);
    io_printf(io, "  free ram:  %u KB (~%u.%u MB)\n",
              free_bytes >> 10, free_bytes >> 20,
              ((free_bytes & 0xFFFFFU) * 10U) >> 20);
    io_printf(io, "  display:   %ux%u 1-bit\n", g_fb->width, g_fb->height);
    io_printf(io, "  uptime:    %u s (%u VBL ticks)\n", via_get_seconds(), via_get_ticks());
    return 0;
}

static int cmd_mem(cmd_io_t *io, int argc, char **argv)
{
    if (argc < 2) { io_puts(io, "usage: mem <hexaddr> [len]\n"); return 1; }
    uint32_t addr = parse_hex(argv[1]);
    uint32_t len = (argc >= 3) ? parse_hex(argv[2]) : 64U;
    if (len == 0 || len > 512) len = 64;

    for (uint32_t off = 0; off < len; off += 16) {
        io_printf(io, "%08x: ", addr + off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len) io_printf(io, "%02x ", MMIO8(addr + off + i));
            else io_puts(io, "   ");
        }
        io_putc(io, ' ');
        for (uint32_t i = 0; i < 16 && off + i < len; i++) {
            uint8_t b = MMIO8(addr + off + i);
            io_putc(io, (b >= 0x20 && b <= 0x7E) ? (char)b : '.');
        }
        io_putc(io, '\n');
    }
    return 0;
}

/* ---- Tokenizer with 'single', "double", \escape, $VAR/$?, and globbing ---- */

static bool is_ident_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static bool is_valid_var_assign(const char *tok)
{
    if (!tok || (!((tok[0] >= 'A' && tok[0] <= 'Z') ||
                   (tok[0] >= 'a' && tok[0] <= 'z') || tok[0] == '_')))
        return false;
    const char *p = tok + 1;
    while (*p && *p != '=') {
        if (!is_ident_char(*p))
            return false;
        p++;
    }
    return *p == '=';
}

static int tokenize_stage(const char *stage, char *pool, size_t pool_cap,
                          char **argv, int max_args,
                          char **out_redir, bool *out_append, char **in_redir)
{
    int argc = 0;
    size_t ppos = 0;
    const char *p = stage;
    *out_redir = NULL;
    *out_append = false;
    *in_redir = NULL;

    while (*p && argc < max_args) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        /* Handle redirection operators '>', '>>', '<' */
        int redir_kind = 0; /* 1=>, 2=>>, 3=< */
        if (*p == '>') {
            p++;
            if (*p == '>') { redir_kind = 2; p++; }
            else { redir_kind = 1; }
            while (*p == ' ' || *p == '\t') p++;
        } else if (*p == '<') {
            redir_kind = 3;
            p++;
            while (*p == ' ' || *p == '\t') p++;
        }

        char *tok_start = pool + ppos;
        bool had_quotes = false;

        /* Tilde expansion: leading ~ or ~/... expands to $HOME */
        if (*p == '~' && (p[1] == '\0' || p[1] == '/' || p[1] == ' ' || p[1] == '\t')) {
            const char *home = env_get("HOME");
            if (home) {
                while (*home && ppos + 1 < pool_cap)
                    pool[ppos++] = *home++;
                p++;
            }
        }

        while (*p && *p != ' ' && *p != '\t' && *p != '>' && *p != '<') {
            if (*p == '\'') {
                had_quotes = true;
                p++;
                while (*p && *p != '\'') {
                    if (ppos + 1 < pool_cap) pool[ppos++] = *p;
                    p++;
                }
                if (*p == '\'') p++;
            } else if (*p == '"') {
                had_quotes = true;
                p++;
                while (*p && *p != '"') {
                    if (*p == '\\' && p[1]) {
                        p++;
                        if (ppos + 1 < pool_cap) pool[ppos++] = *p++;
                    } else if (*p == '$') {
                        p++;
                        if (*p == '?') {
                            p++;
                            char nb[12];
                            int v = g_last_status, n = 0;
                            if (v == 0) nb[n++] = '0';
                            else {
                                int u = v < 0 ? -v : v;
                                while (u) { nb[n++] = (char)('0' + (u % 10)); u /= 10; }
                                if (v < 0) nb[n++] = '-';
                            }
                            while (n > 0 && ppos + 1 < pool_cap) pool[ppos++] = nb[--n];
                        } else {
                            char key[ENV_KEY_MAX];
                            size_t kn = 0;
                            bool braced = (*p == '{');
                            if (braced) p++;
                            while (*p && kn + 1 < sizeof(key) && is_ident_char(*p))
                                key[kn++] = *p++;
                            if (braced && *p == '}') p++;
                            key[kn] = '\0';
                            const char *val = env_get(key);
                            if (val) {
                                while (*val && ppos + 1 < pool_cap)
                                    pool[ppos++] = *val++;
                            }
                        }
                    } else {
                        if (ppos + 1 < pool_cap) pool[ppos++] = *p;
                        p++;
                    }
                }
                if (*p == '"') p++;
            } else if (*p == '\\' && p[1]) {
                p++;
                if (ppos + 1 < pool_cap) pool[ppos++] = *p++;
            } else if (*p == '$') {
                p++;
                if (*p == '?') {
                    p++;
                    char nb[12];
                    int v = g_last_status, n = 0;
                    if (v == 0) nb[n++] = '0';
                    else {
                        int u = v < 0 ? -v : v;
                        while (u) { nb[n++] = (char)('0' + (u % 10)); u /= 10; }
                        if (v < 0) nb[n++] = '-';
                    }
                    while (n > 0 && ppos + 1 < pool_cap) pool[ppos++] = nb[--n];
                } else {
                    char key[ENV_KEY_MAX];
                    size_t kn = 0;
                    bool braced = (*p == '{');
                    if (braced) p++;
                    while (*p && kn + 1 < sizeof(key) && is_ident_char(*p))
                        key[kn++] = *p++;
                    if (braced && *p == '}') p++;
                    key[kn] = '\0';
                    const char *val = env_get(key);
                    if (val) {
                        while (*val && ppos + 1 < pool_cap)
                            pool[ppos++] = *val++;
                    }
                }
            } else {
                if (ppos + 1 < pool_cap) pool[ppos++] = *p;
                p++;
            }
        }
        if (ppos < pool_cap) pool[ppos++] = '\0';

        if (redir_kind == 1) { *out_redir = tok_start; *out_append = false; continue; }
        if (redir_kind == 2) { *out_redir = tok_start; *out_append = true;  continue; }
        if (redir_kind == 3) { *in_redir  = tok_start; continue; }

        /* Expand unquoted globs (* or ?) */
        if (!had_quotes && (kstrchr(tok_start, '*') || kstrchr(tok_start, '?'))) {
            char dir_buf[VFS_MAX_PATH];
            const char *pat = tok_start;
            char *slash = kstrrchr(tok_start, '/');
            if (slash) {
                size_t dlen = (size_t)(slash - tok_start);
                if (dlen == 0) {
                    kstrcpy(dir_buf, "/");
                } else {
                    if (dlen >= sizeof(dir_buf)) dlen = sizeof(dir_buf) - 1;
                    kmemcpy(dir_buf, tok_start, dlen);
                    dir_buf[dlen] = '\0';
                }
                pat = slash + 1;
            } else {
                kstrcpy(dir_buf, vfs_getcwd());
            }

            vfs_dirent_t ent;
            uint32_t idx = 0;
            int matches = 0;
            while (argc < max_args && vfs_readdir(dir_buf, idx++, &ent) == 0) {
                if (ent.name[0] == '.' && pat[0] != '.')
                    continue;
                if (glob_match(pat, ent.name)) {
                    char *dst = pool + ppos;
                    size_t need = (slash ? (size_t)(slash - tok_start) + 1 : 0) + kstrlen(ent.name) + 1;
                    if (ppos + need < pool_cap) {
                        if (slash) {
                            size_t pref = (size_t)(slash - tok_start) + 1;
                            kmemcpy(dst, tok_start, pref);
                            kstrcpy(dst + pref, ent.name);
                        } else {
                            kstrcpy(dst, ent.name);
                        }
                        argv[argc++] = dst;
                        ppos += need;
                        matches++;
                    }
                }
            }
            if (matches == 0 && argc < max_args)
                argv[argc++] = tok_start;
        } else {
            argv[argc++] = tok_start;
        }
    }
    return argc;
}

static int run_single(const char *stage, cmd_io_t *io)
{
    static char pool[512];
    char *argv[MAX_ARGS];
    char *out_redir = NULL, *in_redir = NULL;
    bool out_append = false;

    int argc = tokenize_stage(stage, pool, sizeof(pool), argv, MAX_ARGS,
                              &out_redir, &out_append, &in_redir);
    if (argc == 0)
        return 0;

    /* Handle bare KEY=VALUE assignment (e.g. PATH=/test:$PATH, CURSOR=block, PS1=...) */
    if (argc == 1 && is_valid_var_assign(argv[0])) {
        char *eq = kstrchr(argv[0], '=');
        *eq = '\0';
        env_set(argv[0], eq + 1);
        if (kstrcmp(argv[0], "CURSOR") == 0)
            fb_console_set_cursor_block(kstrcmp(eq + 1, "block") == 0);
        return 0;
    }

    /* Handle '< file' input redirection */
    if (in_redir && !io->in_buf) {
        int ifd = vfs_open(in_redir, O_RDONLY);
        if (ifd < 0) {
            kprintf("cannot open for read: %s\n", in_redir);
            return 1;
        }
        int n = vfs_read(ifd, g_in_redir_buf, PIPE_CAP);
        vfs_close(ifd);
        io->in_buf = g_in_redir_buf;
        io->in_len = (n > 0) ? (uint32_t)n : 0;
    }

    /* Handle '>' / '>>' output redirection */
    if (out_redir && !io->out_buf) {
        int flags = O_WRONLY | O_CREAT | (out_append ? O_APPEND : O_TRUNC);
        io->redir_fd = vfs_open(out_redir, flags);
        if (io->redir_fd < 0) {
            kprintf("cannot open for write: %s\n", out_redir);
            return 1;
        }
    }

    int rc = 0;
    const char *c = argv[0];

    if (kstrcmp(c, "help") == 0) {
        char *hargv[4];
        hargv[0] = "crisp-help";
        int hargc = 1;
        for (int i = 1; i < argc && hargc < 3; i++)
            hargv[hargc++] = argv[i];
        hargv[hargc] = NULL;
        const char *hbin = "/bin/crisp-help";
        if (arch_is_68020()) {
            vfs_stat_t hst;
            if (vfs_stat("/bin020/crisp-help", &hst) == 0)
                hbin = "/bin020/crisp-help";
        }
        syscall_set_stdio(io->in_buf, io->in_len,
                          io->out_buf, &io->out_len, io->out_cap,
                          io->redir_fd);
        rc = proc_spawn(hbin, hargc, hargv, true);
        syscall_clear_stdio();
        if (rc < 0)
            io_puts(io, "help: crisp-help not found\n");
    } else if (kstrcmp(c, "ls") == 0) {
        rc = cmd_ls(io, argc, argv);
    } else if (kstrcmp(c, "cd") == 0) {
        const char *target = (argc >= 2) ? argv[1] : env_get("HOME");
        if (!target) target = "/";
        if (vfs_chdir(target) != 0) {
            io_printf(io, "cd: %s: no such directory\n", target);
            rc = 1;
        }
    } else if (kstrcmp(c, "pwd") == 0) {
        io_printf(io, "%s\n", vfs_getcwd());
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
                if (kstrcmp(argv[i], "CURSOR") == 0)
                    fb_console_set_cursor_block(kstrcmp(eq + 1, "block") == 0);
            }
        }
    } else if (kstrcmp(c, "unset") == 0) {
        for (int i = 1; i < argc; i++) env_unset(argv[i]);
    } else if (kstrcmp(c, "cat") == 0) {
        rc = cmd_cat(io, argc, argv);
    } else if (kstrcmp(c, "echo") == 0) {
        rc = cmd_echo(io, argc, argv);
    } else if (kstrcmp(c, "mkdir") == 0) {
        if (argc < 2 || vfs_mkdir(argv[1]) != 0) { io_puts(io, "mkdir: failed\n"); rc = 1; }
    } else if (kstrcmp(c, "touch") == 0) {
        if (argc >= 2) {
            int fd = vfs_open(argv[1], O_WRONLY | O_CREAT);
            if (fd >= 0) vfs_close(fd);
            else { io_printf(io, "touch: cannot create %s\n", argv[1]); rc = 1; }
        }
    } else if (kstrcmp(c, "rm") == 0) {
        for (int i = 1; i < argc; i++) {
            if (vfs_unlink(argv[i]) != 0) {
                io_printf(io, "rm: failed: %s\n", argv[i]);
                rc = 1;
            }
        }
    } else if (kstrcmp(c, "cp") == 0) {
        rc = cmd_cp(io, argc, argv);
    } else if (kstrcmp(c, "mv") == 0) {
        rc = cmd_mv(io, argc, argv);
    } else if (kstrcmp(c, "grep") == 0) {
        rc = cmd_grep(io, argc, argv);
    } else if (kstrcmp(c, "wc") == 0) {
        rc = cmd_wc(io, argc, argv);
    } else if (kstrcmp(c, "head") == 0) {
        rc = cmd_head(io, argc, argv);
    } else if (kstrcmp(c, "tail") == 0) {
        rc = cmd_tail(io, argc, argv);
    } else if (kstrcmp(c, "stat") == 0) {
        rc = cmd_stat(io, argc, argv);
    } else if (kstrcmp(c, "hexdump") == 0) {
        rc = cmd_hexdump(io, argc, argv);
    } else if (kstrcmp(c, "df") == 0) {
        rc = cmd_df(io);
    } else if (kstrcmp(c, "mount") == 0) {
        rc = cmd_mount(io, argc, argv);
    } else if (kstrcmp(c, "umount") == 0) {
        if (argc < 2 || vfs_umount(argv[1]) != 0) { io_puts(io, "umount: failed\n"); rc = 1; }
    } else if (kstrcmp(c, "test") == 0 || kstrcmp(c, "[") == 0) {
        rc = cmd_test(argc, argv);
    } else if (kstrcmp(c, "source") == 0 || kstrcmp(c, ".") == 0) {
        rc = cmd_source(io, argc, argv);
    } else if (kstrcmp(c, "uname") == 0) {
        io_printf(io, "the crisp %s m68k macintosh\n", CRISP_VERSION);
    } else if (kstrcmp(c, "info") == 0) {
        rc = cmd_info(io);
    } else if (kstrcmp(c, "ticks") == 0) {
        io_printf(io, "vbl_ticks=%u  seconds=%u\n", via_get_ticks(), via_get_seconds());
    } else if (kstrcmp(c, "mem") == 0) {
        rc = cmd_mem(io, argc, argv);
    } else if (kstrcmp(c, "theme") == 0) {
        fb_console_toggle_theme();
    } else if (kstrcmp(c, "clear") == 0) {
        fb_console_clear();
    } else if (kstrcmp(c, "ps") == 0) {
        proc_reap_zombies();
        static const char *st_names[] = { "UNUSED", "READY ", "RUN   ", "SLEEP ", "ZOMBIE" };
        io_puts(io, "  PID  PPID  STATE   TICKS  MEM(KB)  NAME\n");
        for (int i = 0; i < PROC_MAX; i++) {
            proc_t *pr = proc_get(i);
            if (!pr || pr->state == PROC_UNUSED) continue;
            uint32_t mem_kb = (pr->pid == 0)
                ? (uint32_t)((_kernel_end - _kernel_start) >> 10)
                : ((kalloc_pid_bytes(pr->pid) + 1023U) >> 10);
            io_printf(io, "%5u %5u  %s %6u  %7u  %s\n",
                      pr->pid, pr->ppid, st_names[pr->state],
                      pr->ticks, mem_kb, pr->name);
        }
    } else if (kstrcmp(c, "kill") == 0) {
        if (argc < 2) {
            io_puts(io, "usage: kill <pid>\n");
            rc = 1;
        } else {
            uint16_t pid = (uint16_t)parse_uint(argv[1]);
            if (proc_kill(pid) == 0)
                io_printf(io, "killed pid %u\n", (uint32_t)pid);
            else {
                io_printf(io, "kill: no such pid %u\n", (uint32_t)pid);
                rc = 1;
            }
        }
    } else if (kstrcmp(c, "reboot") == 0) {
        kputs("rebooting...\n");
        irq_disable();
        radius_prepare_reset();
        __asm__ __volatile__("reset; movea.l 0x00400004,%%a0; jmp (%%a0)" ::: "a0");
    } else {
        /* Support trailing '&' to spawn in background */
        bool wait_child = true;
        if (argc > 1 && kstrcmp(argv[argc - 1], "&") == 0) {
            wait_child = false;
            argc--;
        }

        /* Execute standalone CRX1 binary via PATH (with stdio pipe/redirection hooks!) */
        char bin_path[VFS_MAX_PATH];
        bool found = false;
        if (kstrchr(c, '/')) {
            kstrncpy(bin_path, c, sizeof(bin_path) - 1);
            bin_path[sizeof(bin_path) - 1] = '\0';
            vfs_stat_t st;
            found = (vfs_stat(bin_path, &st) == 0 && S_ISREG(st.mode));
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
                        found = true;
                        break;
                    }
                }
                if (!sep) break;
                pp = sep + 1;
            }
        }

        if (!found) {
            io_printf(io, "the crisp: %s: command not found\n", c);
            rc = 127;
        } else {
            if (wait_child) {
                syscall_set_stdio(io->in_buf, io->in_len,
                                  io->out_buf, &io->out_len, io->out_cap,
                                  io->redir_fd);
            }
            rc = proc_spawn(bin_path, argc, argv, wait_child);
            if (wait_child)
                syscall_clear_stdio();
            if (rc < 0)
                io_printf(io, "the crisp: %s: exec error (%d)\n", bin_path, rc);
            else if (!wait_child) {
                io_printf(io, "[bg] started pid %d (%s)\n", rc, c);
                rc = 0;
            }
        }
    }

    if (io->redir_fd >= 0) {
        vfs_close(io->redir_fd);
        io->redir_fd = -1;
    }
    return rc;
}

static int execute_pipeline(char *cmd_str)
{
    char *stages[MAX_STAGES];
    int nstages = 0;
    char *p = cmd_str;
    bool in_sq = false, in_dq = false;

    stages[nstages++] = p;
    while (*p && nstages < MAX_STAGES) {
        if (*p == '\'' && !in_dq) in_sq = !in_sq;
        else if (*p == '"' && !in_sq) in_dq = !in_dq;
        else if (*p == '|' && !in_sq && !in_dq) {
            *p++ = '\0';
            stages[nstages++] = p;
            continue;
        }
        p++;
    }

    const char *prev_buf = NULL;
    uint32_t    prev_len = 0;
    int rc = 0;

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
        rc = run_single(stages[i], &io);
        prev_buf = io.out_buf;
        prev_len = io.out_len;
    }
    return rc;
}

static void execute_line(const char *raw_line)
{
    char line[LINE_MAX * 2];
    kstrncpy(line, raw_line, sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';

    /* Strip unquoted '#' comments */
    bool in_sq = false, in_dq = false;
    for (char *s = line; *s; s++) {
        if (*s == '\'' && !in_dq) in_sq = !in_sq;
        else if (*s == '"' && !in_sq) in_dq = !in_dq;
        else if (*s == '#' && !in_sq && !in_dq && (s == line || s[-1] == ' ' || s[-1] == '\t')) {
            *s = '\0';
            break;
        }
    }

    /* Split on unquoted ';', '&&', '||' */
    char *p = line;
    int mode = 0; /* 0 = always, 1 = &&, 2 = || */
    while (*p) {
        char *next = p;
        int next_mode = 0;
        in_sq = false;
        in_dq = false;
        while (*next) {
            if (*next == '\'' && !in_dq) in_sq = !in_sq;
            else if (*next == '"' && !in_sq) in_dq = !in_dq;
            else if (!in_sq && !in_dq) {
                if (*next == ';') {
                    *next++ = '\0';
                    next_mode = 0;
                    break;
                }
                if (next[0] == '&' && next[1] == '&') {
                    *next = '\0';
                    next += 2;
                    next_mode = 1;
                    break;
                }
                if (next[0] == '|' && next[1] == '|') {
                    *next = '\0';
                    next += 2;
                    next_mode = 2;
                    break;
                }
            }
            next++;
        }

        bool should_run = (mode == 0) ||
                          (mode == 1 && g_last_status == 0) ||
                          (mode == 2 && g_last_status != 0);
        if (should_run)
            g_last_status = execute_pipeline(p);

        mode = next_mode;
        p = next;
    }
}

/* ---- Interactive Readline-style TTY Editor (History, Cursor, Tab) ---- */

static void hist_push(const char *line)
{
    if (!line[0]) return;
    if (g_hist_count > 0 && kstrcmp(g_hist[(g_hist_count - 1) % HIST_MAX], line) == 0)
        return;
    kstrncpy(g_hist[g_hist_count % HIST_MAX], line, LINE_MAX - 1);
    g_hist[g_hist_count % HIST_MAX][LINE_MAX - 1] = '\0';
    g_hist_count++;
}

static void redraw_line(const char *prompt, const char *buf, size_t len, size_t cursor)
{
    fb_console_set_cursor(false);
    kputs("\r");
    kputs(prompt);
    for (size_t i = 0; i < len; i++)
        kputc(buf[i]);
    kputs("\x1b[K"); /* clear to end of line */
    size_t back = len - cursor;
    if (back > 0)
        kprintf("\x1b[%uD", (uint32_t)back);
    fb_console_set_cursor(true);
}

static bool add_completion(char matches[][VFS_MAX_NAME + 2], int *count, int max_m, const char *name)
{
    for (int i = 0; i < *count; i++) {
        if (kstrcmp(matches[i], name) == 0)
            return false;
    }
    if (*count < max_m) {
        kstrncpy(matches[*count], name, VFS_MAX_NAME);
        matches[*count][VFS_MAX_NAME] = '\0';
        (*count)++;
        return true;
    }
    return false;
}

static bool try_tab_complete(char *buf, size_t *len, size_t *cursor, size_t cap)
{
    /* Find start of token ending at *cursor */
    size_t tok_start = *cursor;
    while (tok_start > 0 && buf[tok_start - 1] != ' ' && buf[tok_start - 1] != '\t')
        tok_start--;
    size_t tok_len = *cursor - tok_start;
    bool is_cmd = (tok_start == 0);

    char prefix[64];
    if (tok_len >= sizeof(prefix)) return false;
    kmemcpy(prefix, buf + tok_start, tok_len);
    prefix[tok_len] = '\0';

    static char matches[32][VFS_MAX_NAME + 2];
    int match_count = 0;
    size_t replace_start = tok_start;
    size_t replace_len = tok_len;

    if (is_cmd && !kstrchr(prefix, '/')) {
        /* Search builtins */
        for (int i = 0; g_builtins[i]; i++) {
            if (kstrncmp(g_builtins[i], prefix, tok_len) == 0)
                add_completion(matches, &match_count, 32, g_builtins[i]);
        }
        /* Search every directory in $PATH */
        const char *path_env = env_get("PATH");
        if (!path_env) path_env = "/bin";
        const char *pp = path_env;
        while (*pp) {
            const char *sep = kstrchr(pp, ':');
            size_t dlen = sep ? (size_t)(sep - pp) : kstrlen(pp);
            char dir[VFS_MAX_PATH];
            if (dlen > 0 && dlen < sizeof(dir)) {
                kmemcpy(dir, pp, dlen);
                dir[dlen] = '\0';
                vfs_dirent_t ent;
                uint32_t idx = 0;
                while (vfs_readdir(dir, idx++, &ent) == 0) {
                    if (ent.name[0] == '.') continue;
                    if (kstrncmp(ent.name, prefix, tok_len) == 0)
                        add_completion(matches, &match_count, 32, ent.name);
                }
            }
            if (!sep) break;
            pp = sep + 1;
        }
    } else {
        /* File/directory completion (with ~ home expansion) */
        if (kstrcmp(prefix, "~") == 0) {
            if (*len + 2 < cap) {
                kmemmove(buf + *cursor + 1, buf + *cursor, *len - *cursor + 1);
                buf[(*cursor)++] = '/';
                (*len)++;
            }
            return false;
        }

        char dir[VFS_MAX_PATH];
        const char *leaf = prefix;
        char *slash = kstrrchr(prefix, '/');
        if (slash) {
            size_t dlen = (size_t)(slash - prefix);
            if (dlen == 0) {
                kstrcpy(dir, "/");
            } else if (prefix[0] == '~' && (dlen == 1 || prefix[1] == '/')) {
                const char *home = env_get("HOME");
                if (!home || !home[0]) home = "/";
                kstrncpy(dir, home, sizeof(dir) - 1);
                dir[sizeof(dir) - 1] = '\0';
                if (dlen > 1) {
                    size_t hlen = kstrlen(dir);
                    size_t rem = dlen - 1;
                    if (hlen + rem < sizeof(dir)) {
                        kmemcpy(dir + hlen, prefix + 1, rem);
                        dir[hlen + rem] = '\0';
                    }
                }
            } else {
                if (dlen >= sizeof(dir)) dlen = sizeof(dir) - 1;
                kmemcpy(dir, prefix, dlen);
                dir[dlen] = '\0';
            }
            leaf = slash + 1;
            replace_start = tok_start + (size_t)(slash - prefix) + 1;
            replace_len = *cursor - replace_start;
        } else {
            kstrcpy(dir, vfs_getcwd());
        }
        size_t llen = kstrlen(leaf);
        vfs_dirent_t ent;
        uint32_t idx = 0;
        while (vfs_readdir(dir, idx++, &ent) == 0) {
            if (ent.name[0] == '.' && leaf[0] != '.') continue;
            if (kstrncmp(ent.name, leaf, llen) == 0) {
                char item[VFS_MAX_NAME + 2];
                kstrcpy(item, ent.name);
                if (S_ISDIR(ent.mode))
                    kstrcpy(item + kstrlen(item), "/");
                add_completion(matches, &match_count, 32, item);
            }
        }
    }

    if (match_count == 0)
        return false;

    /* Compute longest common prefix across all matches */
    size_t lcp = kstrlen(matches[0]);
    for (int i = 1; i < match_count; i++) {
        size_t j = 0;
        while (j < lcp && matches[0][j] == matches[i][j])
            j++;
        lcp = j;
    }

    if (lcp > replace_len) {
        size_t add = lcp - replace_len;
        if (*len + add + 1 < cap) {
            kmemmove(buf + *cursor + add, buf + *cursor, *len - *cursor + 1);
            kmemcpy(buf + *cursor, matches[0] + replace_len, add);
            *len += add;
            *cursor += add;
        }
        /* Append space if exact single non-directory match */
        if (match_count == 1 && matches[0][lcp - 1] != '/' && *len + 2 < cap) {
            kmemmove(buf + *cursor + 1, buf + *cursor, *len - *cursor + 1);
            buf[(*cursor)++] = ' ';
            (*len)++;
        }
        return false;
    }

    /* Multiple matches with no further common prefix: display candidates! */
    if (match_count > 1) {
        fb_console_set_cursor(false);
        kputc('\n');
        for (int i = 0; i < match_count; i++) {
            kputs(matches[i]);
            kputs("  ");
        }
        kputc('\n');
        return true; /* caller should re-print prompt on new line */
    }
    return false;
}

static void read_line(const char *prompt, char *buf, size_t cap)
{
    size_t len = 0;
    size_t cursor = 0;
    int hist_pos = g_hist_count;
    buf[0] = '\0';

    kputs(prompt);
    fb_console_set_cursor(true);

    for (;;) {
        char c = kbd_getc();

        if (c == '\r' || c == '\n') {
            fb_console_set_cursor(false);
            kputc('\n');
            buf[len] = '\0';
            hist_push(buf);
            return;
        } else if (c == 0x03 || c == 0x07 || c == 0x1A) { /* Ctrl-C / Ctrl-G / Ctrl-Z: abort line */
            fb_console_set_cursor(false);
            kputs(c == 0x03 ? "^C\n" : (c == 0x1A ? "^Z\n" : "\n"));
            buf[0] = '\0';
            return;
        } else if (c == 0x0C) { /* Ctrl-L: clear screen & redraw */
            fb_console_clear();
            redraw_line(prompt, buf, len, cursor);
        } else if (c == 0x01) { /* Ctrl-A: start of line */
            cursor = 0;
            redraw_line(prompt, buf, len, cursor);
        } else if (c == 0x02) { /* Ctrl-B: backward char */
            if (cursor > 0) { cursor--; redraw_line(prompt, buf, len, cursor); }
        } else if (c == 0x05) { /* Ctrl-E: end of line */
            cursor = len;
            redraw_line(prompt, buf, len, cursor);
        } else if (c == 0x06) { /* Ctrl-F: forward char */
            if (cursor < len) { cursor++; redraw_line(prompt, buf, len, cursor); }
        } else if (c == 0x0B) { /* Ctrl-K: kill to end */
            len = cursor;
            buf[len] = '\0';
            redraw_line(prompt, buf, len, cursor);
        } else if (c == 0x10) { /* Ctrl-P: previous history */
            if (hist_pos > 0 && hist_pos > g_hist_count - HIST_MAX) {
                hist_pos--;
                kstrncpy(buf, g_hist[hist_pos % HIST_MAX], cap - 1);
                buf[cap - 1] = '\0';
                len = kstrlen(buf);
                cursor = len;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == 0x0E) { /* Ctrl-N: next history */
            if (hist_pos < g_hist_count) {
                hist_pos++;
                if (hist_pos == g_hist_count) buf[0] = '\0';
                else {
                    kstrncpy(buf, g_hist[hist_pos % HIST_MAX], cap - 1);
                    buf[cap - 1] = '\0';
                }
                len = kstrlen(buf);
                cursor = len;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == 0x14) { /* Ctrl-T: transpose two chars */
            if (len >= 2 && cursor > 0) {
                size_t p = (cursor == len) ? (len - 1) : cursor;
                char tmp = buf[p - 1];
                buf[p - 1] = buf[p];
                buf[p] = tmp;
                if (cursor < len) cursor++;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == 0x15) { /* Ctrl-U: kill from start of line to cursor */
            if (cursor > 0) {
                kmemmove(buf, buf + cursor, len - cursor + 1);
                len -= cursor;
                cursor = 0;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == 0x17) { /* Ctrl-W: delete previous word */
            size_t old = cursor;
            while (cursor > 0 && buf[cursor - 1] == ' ') cursor--;
            while (cursor > 0 && buf[cursor - 1] != ' ') cursor--;
            size_t del = old - cursor;
            if (del > 0) {
                kmemmove(buf + cursor, buf + old, len - old + 1);
                len -= del;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == '\t') { /* Tab completion */
            (void)try_tab_complete(buf, &len, &cursor, cap);
            redraw_line(prompt, buf, len, cursor);
        } else if (c == 0x04) { /* Ctrl-D: forward delete at cursor */
            if (cursor < len) {
                kmemmove(buf + cursor, buf + cursor + 1, len - cursor);
                len--;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == '\b' || c == 0x7F) {
            if (cursor > 0) {
                kmemmove(buf + cursor - 1, buf + cursor, len - cursor + 1);
                cursor--;
                len--;
                redraw_line(prompt, buf, len, cursor);
            }
        } else if (c == 0x1B) { /* Escape sequence (arrows, Home, End, Delete) */
            char c1 = kbd_getc();
            if (c1 == '[') {
                char c2 = kbd_getc();
                if (c2 == 'D' && cursor > 0) { /* Left */
                    cursor--;
                    redraw_line(prompt, buf, len, cursor);
                } else if (c2 == 'C' && cursor < len) { /* Right */
                    cursor++;
                    redraw_line(prompt, buf, len, cursor);
                } else if (c2 == 'H') { /* Home */
                    cursor = 0;
                    redraw_line(prompt, buf, len, cursor);
                } else if (c2 == 'F') { /* End */
                    cursor = len;
                    redraw_line(prompt, buf, len, cursor);
                } else if (c2 >= '0' && c2 <= '9') {
                    char c3 = kbd_getc(); /* consume '~' */
                    if (c2 == '3' && c3 == '~' && cursor < len) { /* Forward Delete */
                        kmemmove(buf + cursor, buf + cursor + 1, len - cursor);
                        len--;
                        redraw_line(prompt, buf, len, cursor);
                    } else if (c2 == '1' && c3 == '~') {
                        cursor = 0;
                        redraw_line(prompt, buf, len, cursor);
                    } else if (c2 == '4' && c3 == '~') {
                        cursor = len;
                        redraw_line(prompt, buf, len, cursor);
                    }
                } else if (c2 == 'A') { /* Up: older history */
                    int oldest = (g_hist_count > HIST_MAX) ? (g_hist_count - HIST_MAX) : 0;
                    if (hist_pos > oldest) {
                        hist_pos--;
                        kstrncpy(buf, g_hist[hist_pos % HIST_MAX], cap - 1);
                        buf[cap - 1] = '\0';
                        len = kstrlen(buf);
                        cursor = len;
                        redraw_line(prompt, buf, len, cursor);
                    }
                } else if (c2 == 'B') { /* Down: newer history */
                    if (hist_pos < g_hist_count) {
                        hist_pos++;
                        if (hist_pos == g_hist_count) {
                            buf[0] = '\0';
                        } else {
                            kstrncpy(buf, g_hist[hist_pos % HIST_MAX], cap - 1);
                            buf[cap - 1] = '\0';
                        }
                        len = kstrlen(buf);
                        cursor = len;
                        redraw_line(prompt, buf, len, cursor);
                    }
                }
            }
        } else if (c >= 0x20 && c <= 0x7E && len + 1 < cap) {
            kmemmove(buf + cursor + 1, buf + cursor, len - cursor + 1);
            buf[cursor++] = c;
            len++;
            if (cursor == len) {
                fb_console_set_cursor(false);
                kputc(c);
                fb_console_set_cursor(true);
            } else {
                redraw_line(prompt, buf, len, cursor);
            }
        }
    }
}

static void format_prompt(char *out, size_t cap)
{
    const char *user = env_get("USER");
    const char *home = env_get("HOME");
    const char *cwd  = vfs_getcwd();
    bool home_ok = (env_get("HOME_MOUNTED") && kstrcmp(env_get("HOME_MOUNTED"), "1") == 0);
    if (!user || !user[0]) user = "the crisp";

    /* Build tilde-collapsed cwd */
    char short_cwd[VFS_MAX_PATH];
    if (home_ok && home && kstrlen(home) > 1 &&
        kstrncmp(cwd, home, kstrlen(home)) == 0 &&
        (cwd[kstrlen(home)] == '\0' || cwd[kstrlen(home)] == '/')) {
        kstrcpy(short_cwd, "~");
        kstrncpy(short_cwd + 1, cwd + kstrlen(home), sizeof(short_cwd) - 2);
        short_cwd[sizeof(short_cwd) - 1] = '\0';
    } else {
        kstrncpy(short_cwd, cwd, sizeof(short_cwd) - 1);
        short_cwd[sizeof(short_cwd) - 1] = '\0';
    }

    const char *ps1 = home_ok ? env_get("PS1") : NULL;
    if (!ps1 || !ps1[0]) {
        kstrncpy(out, user, cap - 1);
        out[cap - 1] = '\0';
        if (!home_ok && kstrlen(out) + 12 < cap)
            kstrcpy(out + kstrlen(out), " (no home)");
        if (kstrlen(out) + 2 < cap)
            kstrcpy(out + kstrlen(out), ":");
        if (kstrlen(out) + kstrlen(short_cwd) + 3 < cap) {
            kstrcpy(out + kstrlen(out), short_cwd);
            kstrcpy(out + kstrlen(out), "# ");
        }
        return;
    }

    /* Expand PS1 escapes: \u (user), \w (cwd with ~), \h (hostname) */
    size_t pos = 0;
    for (const char *p = ps1; *p && pos + 1 < cap; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            const char *rep = NULL;
            if (*p == 'u') rep = user;
            else if (*p == 'w') rep = short_cwd;
            else if (*p == 'h') rep = "the-crisp";
            if (rep) {
                while (*rep && pos + 1 < cap)
                    out[pos++] = *rep++;
            } else {
                out[pos++] = *p;
            }
        } else {
            out[pos++] = *p;
        }
    }
    out[pos] = '\0';
}

static void source_if_exists(const char *path)
{
    vfs_stat_t st;
    if (vfs_stat(path, &st) == 0 && S_ISREG(st.mode)) {
        char *sargv[2] = { "source", (char *)path };
        cmd_io_t io = { NULL, 0, NULL, 0, 0, -1 };
        cmd_source(&io, 2, sargv);
    }
}

void shell_run(const boot_info_t *bi, const fb_info_t *fb)
{
    g_bi = bi;
    g_fb = fb;

    /* Source ~/.profile and ~/.bashrc on startup when home is mounted */
    const char *hm = env_get("HOME_MOUNTED");
    if (hm && kstrcmp(hm, "1") == 0) {
        const char *home = env_get("HOME");
        if (home) {
            char rc[VFS_MAX_PATH];
            kstrcpy(rc, home);
            kstrcpy(rc + kstrlen(rc), "/.profile");
            source_if_exists(rc);

            kstrcpy(rc, home);
            kstrcpy(rc + kstrlen(rc), "/.bashrc");
            source_if_exists(rc);

            /* Auto-bring-up networking from ~/.config/network/interfaces */
            {
                const char *nbin = arch_is_68020() ? "/bin020/net" : "/bin/net";
                vfs_stat_t nst;
                if (vfs_stat(nbin, &nst) != 0)
                    nbin = "/bin/net";
                if (vfs_stat(nbin, &nst) == 0) {
                    char *nargv[3] = { "net", "up", "--auto" };
                    proc_spawn(nbin, 3, nargv, true);
                }
            }
        }
    }

    char line[LINE_MAX];
    char prompt[VFS_MAX_PATH + 32];
    for (;;) {
        format_prompt(prompt, sizeof(prompt));
        read_line(prompt, line, sizeof(line));
        execute_line(line);
    }
}
