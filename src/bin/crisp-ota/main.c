/*
 * /bin/crisp-ota — Over-the-network OS and App updater for the crisp OS
 *
 * Listens on UDP 4712 (LAN discovery) and TCP 4712 (framed OTA sessions).
 * Supports:
 *   - CMD_INFO       : report CPU arch (68000/68020), free RAM, /dev/boot size
 *   - CMD_STAT_CRC   : return file size + CRC32 so host skips unchanged files
 *   - CMD_STOP_APP   : stop running instances of an app before updating it
 *   - CMD_PUT_FILE   : stream file -> verify CRC32 -> atomic rename()
 *   - CMD_FLASH_BOOT : stage + verify CRC32 & 'LK'/'BD' magic -> flash /dev/boot
 *   - CMD_REBOOT     : flush filesystems and reboot into updated OS
 */
#include <crisp_user.h>
#include <signal.h>

extern int32_t sys_call1(uint32_t num, uint32_t a1);

#define OTA_PORT            4712
#define OTA_MAGIC           0x4F544131UL /* "OTA1" */
#define OTA_PROTO_VER       2
#define OTA_HDR_LEN         16

#define CMD_INFO            0x01
#define CMD_STAT_CRC        0x02
#define CMD_STOP_APP        0x03
#define CMD_PUT_FILE        0x04
#define CMD_FLASH_BOOT      0x05
#define CMD_REBOOT          0x06
#define CMD_GET_FILE        0x07
#define CMD_DELETE          0x08

#define ST_OK               0
#define ST_ENOENT           1
#define ST_BAD_CRC          2
#define ST_BAD_MAGIC        3
#define ST_IO_ERR           4
#define ST_NO_MEM           5
#define ST_BAD_REQ          6

#define PUT_FLAG_GUI_APP     0x0001U
#define PUT_FLAG_LZ4         0x0002U
#define PUT_FLAG_VERIFY_DISK 0x0004U
#define FLASH_FLAG_REBOOT    0x0001U
#define FLASH_FLAG_LZ4       0x0002U

#define OTA_CHUNK_SZ        32768
#define OTA_FLASH_CHUNK_SZ  32768
#define OTA_RAM_BUF_MAX     262144UL
#define OTA_MAX_PATH        240
#define OTA_BOOT_PATH       "/dev/boot"
#define OTA_BOOT_TMP        "/tmp/.ota_boot"

static uint8_t *g_io_buf;
static uint8_t *g_comp_buf;
static uint32_t g_crc_table[256];
static int      g_crc_ready = 0;

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

static void crc32_init_table(void)
{
    if (g_crc_ready)
        return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int b = 0; b < 8; b++)
            c = (c & 1U) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *buf, uint32_t len)
{
    crc32_init_table();
    uint32_t c = ~crc;
    for (uint32_t i = 0; i < len; i++)
        c = g_crc_table[(c ^ buf[i]) & 0xFFU] ^ (c >> 8);
    return ~c;
}

static int lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                uint8_t *dst, uint32_t dst_len)
{
    const uint8_t *ip = src;
    const uint8_t *iend = src + src_len;
    uint8_t *op = dst;
    uint8_t *oend = dst + dst_len;

    while (ip < iend) {
        uint8_t token = *ip++;
        uint32_t lit_len = (uint32_t)(token >> 4);
        if (lit_len == 15U) {
            uint8_t s;
            do {
                if (ip >= iend)
                    return -1;
                s = *ip++;
                lit_len += s;
            } while (s == 255U);
        }
        if (lit_len > (uint32_t)(iend - ip) || lit_len > (uint32_t)(oend - op))
            return -1;
        if (lit_len > 0) {
            memcpy(op, ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip >= iend)
            break;
        if ((uint32_t)(iend - ip) < 2U)
            return -1;
        uint32_t offset = (uint32_t)ip[0] | ((uint32_t)ip[1] << 8);
        ip += 2;
        if (offset == 0 || offset > (uint32_t)(op - dst))
            return -1;
        uint32_t match_len = (uint32_t)(token & 0x0FU) + 4U;
        if ((token & 0x0FU) == 15U) {
            uint8_t s;
            do {
                if (ip >= iend)
                    return -1;
                s = *ip++;
                match_len += s;
            } while (s == 255U);
        }
        if (match_len > (uint32_t)(oend - op))
            return -1;
        const uint8_t *ref = op - offset;
        while (match_len--)
            *op++ = *ref++;
    }
    return (op == oend) ? 0 : -1;
}

static int tcp_recv_exact(int fd, void *buf, uint32_t len);

/* Receive one LZ4-framed block (<= max_out bytes) into dst.
 * Returns raw_len (>0) on success, -1 on TCP error, -2 on corrupt stream. */
static int recv_lz4_block(int fd, uint32_t *stream_rem,
                          uint8_t *dst, uint32_t max_out)
{
    if (*stream_rem < 8U)
        return -2;
    uint8_t bhdr[8];
    if (tcp_recv_exact(fd, bhdr, 8) != 0)
        return -1;
    *stream_rem -= 8U;

    uint32_t raw_len  = get_be32(bhdr + 0);
    uint32_t comp_len = get_be32(bhdr + 4);
    if (raw_len == 0 || raw_len > max_out || comp_len == 0 ||
        comp_len > raw_len || comp_len > *stream_rem) {
        return -2;
    }

    if (comp_len == raw_len) {
        if (tcp_recv_exact(fd, dst, raw_len) != 0)
            return -1;
        *stream_rem -= raw_len;
        return (int)raw_len;
    }

    if (tcp_recv_exact(fd, g_comp_buf, comp_len) != 0)
        return -1;
    *stream_rem -= comp_len;
    if (lz4_decompress_block(g_comp_buf, comp_len, dst, raw_len) != 0)
        return -2;
    return (int)raw_len;
}

static int tcp_recv_exact(int fd, void *buf, uint32_t len)
{
    uint8_t *dst = (uint8_t *)buf;
    uint32_t got = 0;
    uint32_t idle_ticks = 0;

    while (got < len) {
        int r = recv(fd, dst + got, len - got, 0);
        if (r > 0) {
            got += (uint32_t)r;
            idle_ticks = 0;
        } else if (r == 0) {
            return -1;
        } else {
            if (++idle_ticks > 1800) /* ~30s stall timeout */
                return -1;
            sleep_ticks(1);
        }
    }
    return 0;
}

static int tcp_send_all(int fd, const void *buf, uint32_t len)
{
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t sent = 0;
    uint32_t idle_ticks = 0;

    while (sent < len) {
        int w = send(fd, src + sent, len - sent, 0);
        if (w > 0) {
            sent += (uint32_t)w;
            idle_ticks = 0;
        } else if (w == 0) {
            return -1;
        } else {
            if (++idle_ticks > 600)
                return -1;
            sleep_ticks(1);
        }
    }
    return 0;
}

static int tcp_drain(int fd, uint32_t len)
{
    while (len > 0) {
        uint32_t chunk = len > OTA_FLASH_CHUNK_SZ ? (uint32_t)OTA_FLASH_CHUNK_SZ : len;
        if (tcp_recv_exact(fd, g_io_buf, chunk) != 0)
            return -1;
        len -= chunk;
    }
    return 0;
}

static int send_resp(int fd, uint16_t status, uint32_t arg1,
                     const void *payload, uint32_t plen)
{
    uint8_t hdr[OTA_HDR_LEN];
    put_be32(hdr + 0,  OTA_MAGIC);
    put_be16(hdr + 4,  status);
    put_be16(hdr + 6,  0);
    put_be32(hdr + 8,  plen);
    put_be32(hdr + 12, arg1);
    if (tcp_send_all(fd, hdr, sizeof(hdr)) != 0)
        return -1;
    if (plen > 0 && payload) {
        if (tcp_send_all(fd, payload, plen) != 0)
            return -1;
    }
    return 0;
}

static uint32_t get_arch_num(void)
{
    sys_hwinfo_t hw;
    memset(&hw, 0, sizeof(hw));
    sys_call1(SYS_HWINFO, (uint32_t)(uintptr_t)&hw);
    return hw.is_68020 ? 68020UL : 68000UL;
}

static uint32_t get_free_ram(void)
{
    sys_meminfo_t mi;
    memset(&mi, 0, sizeof(mi));
    meminfo(&mi);
    return mi.free_bytes;
}

static uint32_t get_boot_size(void)
{
    struct stat st;
    if (stat(OTA_BOOT_PATH, &st) == 0)
        return (uint32_t)st.st_size;
    return 0;
}

static void ensure_parent_dirs(const char *path)
{
    char tmp[OTA_MAX_PATH + 16];
    size_t len = strlen(path);
    if (len >= sizeof(tmp))
        return;
    memcpy(tmp, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
}

static void register_gui_app(const char *dest_path)
{
    /* Only auto-register binaries installed in /bin/<name> */
    if (strncmp(dest_path, "/bin/", 5) != 0)
        return;
    const char *name = dest_path + 5;
    if (!name[0] || strchr(name, '/') != NULL)
        return;

    char entry[128];
    snprintf(entry, sizeof(entry), "%s %s\n", name, dest_path);

    int fd = open("/etc/gui_apps", O_RDONLY);
    if (fd >= 0) {
        static char list_buf[4096];
        int n = read(fd, list_buf, sizeof(list_buf) - 1);
        close(fd);
        if (n > 0) {
            list_buf[n] = '\0';
            /* Check if "<name> " already appears at start of any line */
            size_t nlen = strlen(name);
            const char *p = list_buf;
            while (*p) {
                if (strncmp(p, name, nlen) == 0 && p[nlen] == ' ')
                    return; /* already registered */
                const char *nl = strchr(p, '\n');
                if (!nl)
                    break;
                p = nl + 1;
            }
        }
    }

    fd = open("/etc/gui_apps", O_WRONLY | O_CREAT | O_APPEND);
    if (fd >= 0) {
        write(fd, entry, strlen(entry));
        close(fd);
        printf("  registered GUI app in /etc/gui_apps: %s\n", name);
    }
}

static int proc_is_alive(uint16_t pid)
{
    static sys_procinfo_t procs[32];
    int n = crisp_proc_list(procs, 32);
    for (int i = 0; i < n; i++) {
        if (procs[i].pid == pid && procs[i].state != 0 && procs[i].state != 4)
            return 1;
    }
    return 0;
}

static int handle_cmd_info(int cfd)
{
    uint8_t body[16];
    uint32_t bsz = get_boot_size();
    put_be32(body + 0,  get_arch_num());
    put_be32(body + 4,  get_free_ram());
    put_be32(body + 8,  bsz);
    put_be32(body + 12, OTA_PROTO_VER);
    return send_resp(cfd, ST_OK, bsz, body, sizeof(body));
}

static int handle_cmd_stat_crc(int cfd, uint32_t len)
{
    if (len == 0 || len > OTA_MAX_PATH) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, len) != 0)
        return -1;
    path[len] = '\0';

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);

    uint32_t crc = 0;
    uint32_t total = 0;
    for (;;) {
        int r = read(fd, g_io_buf, OTA_CHUNK_SZ);
        if (r < 0) {
            close(fd);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
        if (r == 0)
            break;
        crc = crc32_update(crc, g_io_buf, (uint32_t)r);
        total += (uint32_t)r;
    }
    close(fd);

    uint8_t body[4];
    put_be32(body, total);
    return send_resp(cfd, ST_OK, crc, body, sizeof(body));
}

static int handle_cmd_get_file(int cfd, uint32_t len)
{
    if (len == 0 || len > OTA_MAX_PATH) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, len) != 0)
        return -1;
    path[len] = '\0';

    struct stat st;
    if (stat(path, &st) != 0 || st.st_size > 65536U)
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);

    uint32_t fsz = (uint32_t)st.st_size;
    uint8_t *buf = (fsz > 0) ? (uint8_t *)malloc(fsz) : NULL;
    if (fsz > 0 && !buf) {
        close(fd);
        return send_resp(cfd, ST_NO_MEM, 0, NULL, 0);
    }

    uint32_t got = 0;
    while (got < fsz) {
        int r = read(fd, buf + got, fsz - got);
        if (r <= 0)
            break;
        got += (uint32_t)r;
    }
    close(fd);

    uint32_t crc = (got > 0) ? crc32_update(0, buf, got) : 0;
    int rc = send_resp(cfd, ST_OK, crc, buf, got);
    if (buf)
        free(buf);
    return rc;
}

static int handle_cmd_stop_app(int cfd, uint32_t len)
{
    if (len == 0 || len > 63) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char name[64];
    if (tcp_recv_exact(cfd, name, len) != 0)
        return -1;
    name[len] = '\0';

    /* Never kill critical system processes or ourselves */
    if (strcmp(name, "init") == 0 ||
        strcmp(name, "sh") == 0 ||
        strcmp(name, "crisp-ota") == 0) {
        return send_resp(cfd, ST_OK, 0, NULL, 0);
    }

    int my_pid = getpid();
    static sys_procinfo_t procs[32];
    uint16_t targets[16];
    int ntargets = 0;

    int n = crisp_proc_list(procs, 32);
    for (int i = 0; i < n && ntargets < 16; i++) {
        if (procs[i].pid <= 1 || (int)procs[i].pid == my_pid)
            continue;
        if (strcmp(procs[i].name, name) == 0)
            targets[ntargets++] = procs[i].pid;
    }

    uint32_t stopped = 0;
    for (int i = 0; i < ntargets; i++) {
        uint16_t pid = targets[i];
        printf("  stopping running '%s' (PID %u)...\n", name, (unsigned)pid);
        kill((int)pid, SIGTERM);
        int waited = 0;
        while (proc_is_alive(pid) && waited < 30) {
            sleep_ticks(2);
            waited += 2;
        }
        if (proc_is_alive(pid)) {
            kill((int)pid, SIGKILL);
            waited = 0;
            while (proc_is_alive(pid) && waited < 30) {
                sleep_ticks(2);
                waited += 2;
            }
        }
        stopped++;
    }

    return send_resp(cfd, ST_OK, stopped, NULL, 0);
}

static int handle_cmd_put_file(int cfd, uint16_t flags, uint32_t len, uint32_t expected_crc)
{
    if (len < 3) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    uint8_t plen_buf[2];
    if (tcp_recv_exact(cfd, plen_buf, 2) != 0)
        return -1;
    uint16_t plen = get_be16(plen_buf);
    if (plen == 0 || plen > OTA_MAX_PATH || (uint32_t)plen + 2U > len) {
        tcp_drain(cfd, len - 2U);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, plen) != 0)
        return -1;
    path[plen] = '\0';

    uint32_t wire_len = len - 2U - (uint32_t)plen;
    if (path[0] != '/') {
        tcp_drain(cfd, wire_len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    int use_lz4 = (flags & PUT_FLAG_LZ4) != 0;
    uint32_t stream_rem = wire_len;
    uint32_t raw_total = wire_len;

    if (use_lz4) {
        if (stream_rem < 4U) {
            tcp_drain(cfd, stream_rem);
            return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
        }
        uint8_t rlen_buf[4];
        if (tcp_recv_exact(cfd, rlen_buf, 4) != 0)
            return -1;
        stream_rem -= 4U;
        raw_total = get_be32(rlen_buf);
    }

    ensure_parent_dirs(path);

    char tmp_path[OTA_MAX_PATH + 12];
    snprintf(tmp_path, sizeof(tmp_path), "%s.ota.tmp", path);

    /* Prefer full RAM buffering for files up to 256 KB so TCP stays hot
     * with zero interleaved SCSI writes, then flush in 32 KB CrispFS writes. */
    uint8_t *ram_buf = NULL;
    if (raw_total > 0 && raw_total <= OTA_RAM_BUF_MAX &&
        get_free_ram() > raw_total + 262144UL) {
        ram_buf = (uint8_t *)malloc(raw_total);
    }

    int fd = -1;
    if (!ram_buf) {
        fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0) {
            tcp_drain(cfd, stream_rem);
            printf("  ERROR: open('%s') failed\n", tmp_path);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
    }

    uint32_t got_raw = 0;
    uint32_t crc = 0;
    int io_err = 0;
    int bad_stream = 0;

    while (got_raw < raw_total) {
        uint32_t rem_raw = raw_total - got_raw;
        uint32_t max_blk = rem_raw > OTA_CHUNK_SZ ? OTA_CHUNK_SZ : rem_raw;
        uint8_t *dst = ram_buf ? (ram_buf + got_raw) : g_io_buf;
        int got_blk;

        if (use_lz4) {
            got_blk = recv_lz4_block(cfd, &stream_rem, dst, max_blk);
            if (got_blk == -1) {
                if (ram_buf) free(ram_buf);
                if (fd >= 0) { close(fd); unlink(tmp_path); }
                return -1;
            }
            if (got_blk < 0) {
                bad_stream = 1;
                break;
            }
        } else {
            if (tcp_recv_exact(cfd, dst, max_blk) != 0) {
                if (ram_buf) free(ram_buf);
                if (fd >= 0) { close(fd); unlink(tmp_path); }
                return -1;
            }
            stream_rem -= max_blk;
            got_blk = (int)max_blk;
        }

        crc = crc32_update(crc, dst, (uint32_t)got_blk);
        if (!ram_buf && !io_err) {
            int w = write(fd, dst, (size_t)got_blk);
            if (w != got_blk)
                io_err = 1;
        }
        got_raw += (uint32_t)got_blk;
    }

    if (stream_rem > 0) {
        if (tcp_drain(cfd, stream_rem) != 0) {
            if (ram_buf) free(ram_buf);
            if (fd >= 0) { close(fd); unlink(tmp_path); }
            return -1;
        }
        bad_stream = 1;
    }

    if (bad_stream) {
        if (ram_buf) free(ram_buf);
        if (fd >= 0) { close(fd); unlink(tmp_path); }
        printf("  ERROR: corrupt LZ4 stream for %s\n", path);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    if (crc != expected_crc) {
        if (ram_buf) free(ram_buf);
        if (fd >= 0) { close(fd); unlink(tmp_path); }
        printf("  ERROR: CRC mismatch for %s (got %08lx, want %08lx)\n",
               path, (unsigned long)crc, (unsigned long)expected_crc);
        return send_resp(cfd, ST_BAD_CRC, crc, NULL, 0);
    }

    if (ram_buf) {
        fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0) {
            free(ram_buf);
            printf("  ERROR: open('%s') failed\n", tmp_path);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
        uint32_t off = 0;
        while (off < raw_total) {
            uint32_t chunk = (raw_total - off) > OTA_FLASH_CHUNK_SZ
                             ? OTA_FLASH_CHUNK_SZ : (raw_total - off);
            if (write(fd, ram_buf + off, chunk) != (int)chunk) {
                io_err = 1;
                break;
            }
            off += chunk;
        }
        free(ram_buf);
    }
    close(fd);

    if (io_err) {
        unlink(tmp_path);
        printf("  ERROR: write('%s') failed\n", tmp_path);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    /* Optional disk read-back verification (enabled via PUT_FLAG_VERIFY_DISK). */
    if (flags & PUT_FLAG_VERIFY_DISK) {
        int vfd = open(tmp_path, O_RDONLY);
        uint32_t vcrc = 0;
        uint32_t vtotal = 0;
        if (vfd < 0) {
            unlink(tmp_path);
            printf("  ERROR: cannot reopen '%s' for verification\n", tmp_path);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
        for (;;) {
            int r = read(vfd, g_io_buf, OTA_CHUNK_SZ);
            if (r < 0) {
                close(vfd);
                unlink(tmp_path);
                printf("  ERROR: read-back failed for '%s'\n", tmp_path);
                return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
            }
            if (r == 0)
                break;
            vcrc = crc32_update(vcrc, g_io_buf, (uint32_t)r);
            vtotal += (uint32_t)r;
        }
        close(vfd);
        if (vtotal != raw_total || vcrc != expected_crc) {
            unlink(tmp_path);
            printf("  ERROR: read-back verify failed for %s (%lu bytes, %08lx)\n",
                   path, (unsigned long)vtotal, (unsigned long)vcrc);
            return send_resp(cfd, ST_BAD_CRC, vcrc, NULL, 0);
        }
    }

    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        printf("  ERROR: rename('%s' -> '%s') failed\n", tmp_path, path);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    if (flags & PUT_FLAG_GUI_APP)
        register_gui_app(path);

    printf("  installed %s (%lu bytes, CRC %08lx%s)\n",
           path, (unsigned long)raw_total, (unsigned long)crc,
           use_lz4 ? ", lz4" : "");
    return send_resp(cfd, ST_OK, crc, NULL, 0);
}

static int handle_cmd_flash_boot(int cfd, uint16_t flags, uint32_t len, uint32_t expected_crc)
{
    uint32_t boot_sz = get_boot_size();
    if (boot_sz == 0) {
        tcp_drain(cfd, len);
        printf("  ERROR: %s not found\n", OTA_BOOT_PATH);
        return send_resp(cfd, ST_ENOENT, 0, NULL, 0);
    }

    int use_lz4 = (flags & FLASH_FLAG_LZ4) != 0;
    uint32_t stream_rem = len;
    uint32_t raw_len = len;

    if (use_lz4) {
        if (stream_rem < 4U) {
            tcp_drain(cfd, stream_rem);
            return send_resp(cfd, ST_BAD_REQ, boot_sz, NULL, 0);
        }
        uint8_t rlen_buf[4];
        if (tcp_recv_exact(cfd, rlen_buf, 4) != 0)
            return -1;
        stream_rem -= 4U;
        raw_len = get_be32(rlen_buf);
    }

    if (raw_len < 2048 || raw_len > boot_sz || (raw_len & 511U) != 0) {
        tcp_drain(cfd, stream_rem);
        printf("  ERROR: invalid boot image size %lu (boot_sz=%lu)\n",
               (unsigned long)raw_len, (unsigned long)boot_sz);
        return send_resp(cfd, ST_BAD_REQ, boot_sz, NULL, 0);
    }

    /* Prefer RAM staging when plenty of RAM is free; otherwise stage to /tmp/.ota_boot */
    uint8_t *ram_buf = NULL;
    int stage_fd = -1;
    if (get_free_ram() > raw_len + 262144UL)
        ram_buf = (uint8_t *)malloc(raw_len);

    if (!ram_buf) {
        mkdir("/tmp", 0755);
        stage_fd = open(OTA_BOOT_TMP, O_WRONLY | O_CREAT | O_TRUNC);
        if (stage_fd < 0) {
            tcp_drain(cfd, stream_rem);
            return send_resp(cfd, ST_NO_MEM, 0, NULL, 0);
        }
    }

    printf("  receiving OS boot image (%lu bytes%s via %s)...\n",
           (unsigned long)raw_len, use_lz4 ? " lz4" : "",
           ram_buf ? "RAM" : OTA_BOOT_TMP);

    uint32_t got = 0;
    uint32_t crc = 0;
    uint8_t hdr_lk[2] = { 0, 0 };
    uint8_t mdb_bd[2] = { 0, 0 };
    int io_err = 0;
    int bad_stream = 0;

    while (got < raw_len) {
        uint32_t rem = raw_len - got;
        uint32_t max_blk = rem > OTA_CHUNK_SZ ? OTA_CHUNK_SZ : rem;
        uint8_t *dst = ram_buf ? (ram_buf + got) : g_io_buf;
        int got_blk;

        if (use_lz4) {
            got_blk = recv_lz4_block(cfd, &stream_rem, dst, max_blk);
            if (got_blk == -1) {
                if (ram_buf) free(ram_buf);
                if (stage_fd >= 0) { close(stage_fd); unlink(OTA_BOOT_TMP); }
                return -1;
            }
            if (got_blk < 0) {
                bad_stream = 1;
                break;
            }
        } else {
            if (tcp_recv_exact(cfd, dst, max_blk) != 0) {
                if (ram_buf) free(ram_buf);
                if (stage_fd >= 0) { close(stage_fd); unlink(OTA_BOOT_TMP); }
                return -1;
            }
            stream_rem -= max_blk;
            got_blk = (int)max_blk;
        }

        crc = crc32_update(crc, dst, (uint32_t)got_blk);
        if (got == 0 && got_blk >= 1026) {
            hdr_lk[0] = dst[0];
            hdr_lk[1] = dst[1];
            mdb_bd[0] = dst[1024];
            mdb_bd[1] = dst[1025];
        }
        if (stage_fd >= 0 && !io_err) {
            if (write(stage_fd, dst, (size_t)got_blk) != got_blk)
                io_err = 1;
        }
        got += (uint32_t)got_blk;
    }

    if (stream_rem > 0) {
        if (tcp_drain(cfd, stream_rem) != 0) {
            if (ram_buf) free(ram_buf);
            if (stage_fd >= 0) { close(stage_fd); unlink(OTA_BOOT_TMP); }
            return -1;
        }
        bad_stream = 1;
    }

    if (stage_fd >= 0)
        close(stage_fd);

    if (bad_stream) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        printf("  ERROR: corrupt LZ4 boot stream\n");
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }

    if (io_err) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    if (crc != expected_crc) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        printf("  ERROR: boot image CRC mismatch (got %08lx, want %08lx)\n",
               (unsigned long)crc, (unsigned long)expected_crc);
        return send_resp(cfd, ST_BAD_CRC, crc, NULL, 0);
    }

    if (hdr_lk[0] != 'L' || hdr_lk[1] != 'K' ||
        mdb_bd[0] != 'B' || mdb_bd[1] != 'D') {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        printf("  ERROR: invalid Mac boot/HFS magic (LK=%02x%02x BD=%02x%02x)\n",
               hdr_lk[0], hdr_lk[1], mdb_bd[0], mdb_bd[1]);
        return send_resp(cfd, ST_BAD_MAGIC, 0, NULL, 0);
    }

    printf("  CRC32 %08lx + HFS/boot magic OK — flashing %s...\n",
           (unsigned long)crc, OTA_BOOT_PATH);

    int bfd = open(OTA_BOOT_PATH, O_RDWR);
    if (bfd < 0) {
        if (ram_buf) free(ram_buf); else unlink(OTA_BOOT_TMP);
        printf("  ERROR: open('%s') failed\n", OTA_BOOT_PATH);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }

    if (!ram_buf) {
        stage_fd = open(OTA_BOOT_TMP, O_RDONLY);
        if (stage_fd < 0) {
            close(bfd);
            unlink(OTA_BOOT_TMP);
            return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
        }
    }

    uint32_t written = 0;
    int last_pct = -1;
    int flash_err = 0;
    while (written < raw_len) {
        uint32_t chunk = (raw_len - written) > OTA_FLASH_CHUNK_SZ
                         ? OTA_FLASH_CHUNK_SZ : (raw_len - written);
        const uint8_t *src;
        if (ram_buf) {
            src = ram_buf + written;
        } else {
            int r = read(stage_fd, g_io_buf, chunk);
            if (r != (int)chunk) {
                flash_err = 1;
                break;
            }
            src = g_io_buf;
        }
        int w = write(bfd, src, chunk);
        if (w != (int)chunk) {
            flash_err = 1;
            break;
        }
        written += chunk;
        int pct = (int)((written * 100UL) / raw_len);
        if (pct / 25 != last_pct / 25) {
            printf("  flashing %s: %d%%\n", OTA_BOOT_PATH, pct);
            last_pct = pct;
        }
    }

    close(bfd);
    if (ram_buf) {
        free(ram_buf);
    } else {
        close(stage_fd);
        unlink(OTA_BOOT_TMP);
    }

    if (flash_err) {
        printf("  ERROR: write to %s failed at offset %lu\n",
               OTA_BOOT_PATH, (unsigned long)written);
        return send_resp(cfd, ST_IO_ERR, written, NULL, 0);
    }

    printf("  OS boot image flashed (%lu bytes).\n", (unsigned long)written);
    if (send_resp(cfd, ST_OK, crc, NULL, 0) != 0)
        return -1;

    if (flags & FLASH_FLAG_REBOOT) {
        puts("  rebooting into updated the crisp OS...");
        sleep_ticks(20); /* let TCP ACK reach host */
        crisp_reboot();
    }
    return 0;
}

static int handle_cmd_delete(int cfd, uint32_t len)
{
    if (len == 0 || len > OTA_MAX_PATH) {
        tcp_drain(cfd, len);
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    }
    char path[OTA_MAX_PATH + 1];
    if (tcp_recv_exact(cfd, path, len) != 0)
        return -1;
    path[len] = '\0';
    if (path[0] != '/')
        return send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
    struct stat st;
    if (stat(path, &st) != 0)
        return send_resp(cfd, ST_OK, 0, NULL, 0);
    if (unlink(path) != 0) {
        printf("  ERROR: delete '%s' failed\n", path);
        return send_resp(cfd, ST_IO_ERR, 0, NULL, 0);
    }
    printf("  removed stale %s\n", path);
    return send_resp(cfd, ST_OK, 1, NULL, 0);
}

static void handle_tcp_session(int cfd)
{
    uint8_t hdr[OTA_HDR_LEN];
    for (;;) {
        if (tcp_recv_exact(cfd, hdr, sizeof(hdr)) != 0)
            break;
        uint32_t magic = get_be32(hdr + 0);
        uint16_t cmd   = get_be16(hdr + 4);
        uint16_t flags = get_be16(hdr + 6);
        uint32_t len   = get_be32(hdr + 8);
        uint32_t arg1  = get_be32(hdr + 12);

        if (magic != OTA_MAGIC) {
            send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
            break;
        }

        int rc = 0;
        switch (cmd) {
        case CMD_INFO:
            if (len > 0) tcp_drain(cfd, len);
            rc = handle_cmd_info(cfd);
            break;
        case CMD_STAT_CRC:
            rc = handle_cmd_stat_crc(cfd, len);
            break;
        case CMD_STOP_APP:
            rc = handle_cmd_stop_app(cfd, len);
            break;
        case CMD_PUT_FILE:
            rc = handle_cmd_put_file(cfd, flags, len, arg1);
            break;
        case CMD_FLASH_BOOT:
            rc = handle_cmd_flash_boot(cfd, flags, len, arg1);
            break;
        case CMD_REBOOT:
            if (len > 0) tcp_drain(cfd, len);
            send_resp(cfd, ST_OK, 0, NULL, 0);
            puts("  reboot requested by host...");
            sleep_ticks(20);
            crisp_reboot();
            break;
        case CMD_GET_FILE:
            rc = handle_cmd_get_file(cfd, len);
            break;
        case CMD_DELETE:
            rc = handle_cmd_delete(cfd, len);
            break;
        default:
            if (len > 0) tcp_drain(cfd, len);
            rc = send_resp(cfd, ST_BAD_REQ, 0, NULL, 0);
            break;
        }
        if (rc != 0)
            break;
    }
}

static void poll_udp_discovery(int ufd, const char *ip_str)
{
    uint8_t rx[64];
    struct sockaddr_in peer;
    socklen_t plen = sizeof(peer);
    int n = recvfrom(ufd, rx, sizeof(rx) - 1, 0, (struct sockaddr *)&peer, &plen);
    if (n < 4)
        return;
    rx[n] = '\0';
    if (memcmp(rx, "OTA?", 4) != 0)
        return;

    char reply[96];
    int rlen = snprintf(reply, sizeof(reply), "OTA! %s %lu %lu %lu\n",
                        ip_str,
                        (unsigned long)get_arch_num(),
                        (unsigned long)get_free_ram(),
                        (unsigned long)get_boot_size());
    if (rlen > 0)
        sendto(ufd, reply, (size_t)rlen, 0, (struct sockaddr *)&peer, plen);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    g_io_buf = (uint8_t *)malloc(OTA_FLASH_CHUNK_SZ);
    g_comp_buf = (uint8_t *)malloc(OTA_FLASH_CHUNK_SZ);
    if (!g_io_buf || !g_comp_buf) {
        puts("crisp-ota: out of memory");
        return 1;
    }

    /* Daemons keep only stdio; inherited descriptors can fill the table. */
    for (int fd = 3; fd < 16; fd++)
        close(fd);

    sys_netif_info_t inf;
    memset(&inf, 0, sizeof(inf));
    if (net_info(&inf) != 0 || !inf.present) {
        puts("crisp-ota: no DaynaPORT adapter detected.");
        return 1;
    }

    if (inf.ip == 0) {
        puts("crisp-ota: interface has no IP, running 'net up'...");
        char *nargv[3] = { "net", "up", NULL };
        crisp_spawnp("net", 2, nargv, 1);
        memset(&inf, 0, sizeof(inf));
        net_info(&inf);
        if (inf.ip == 0) {
            puts("crisp-ota: still no IP address. Configure Wi-Fi/network first.");
            return 1;
        }
    }

    int ufd = socket(AF_INET, SOCK_DGRAM, 0);
    if (ufd < 0) {
        puts("crisp-ota: failed to create UDP socket");
        return 1;
    }
    struct sockaddr_in usa;
    memset(&usa, 0, sizeof(usa));
    usa.sin_family = AF_INET;
    usa.sin_port = OTA_PORT;
    usa.sin_addr.s_addr = 0;
    if (bind(ufd, (struct sockaddr *)&usa, sizeof(usa)) != 0) {
        puts("crisp-ota: failed to bind UDP 4712");
        close(ufd);
        return 1;
    }

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        puts("crisp-ota: failed to create TCP socket");
        close(ufd);
        return 1;
    }
    struct sockaddr_in tsa;
    memset(&tsa, 0, sizeof(tsa));
    tsa.sin_family = AF_INET;
    tsa.sin_port = OTA_PORT;
    tsa.sin_addr.s_addr = 0;
    if (bind(lfd, (struct sockaddr *)&tsa, sizeof(tsa)) != 0 ||
        listen(lfd, 2) != 0) {
        puts("crisp-ota: failed to listen on TCP 4712");
        close(lfd);
        close(ufd);
        return 1;
    }

    char ip_str[16];
    net_format_ip(inf.ip, ip_str, sizeof(ip_str));
    uint32_t bsz = get_boot_size();

    puts("=== crisp-ota: over-the-network OS & app updater ===");
    printf("  IP   : %s  (UDP/TCP %d)\n", ip_str, OTA_PORT);
    printf("  Arch : 680%02lu  Free RAM: %lu KB  Boot: %s (%lu KB)\n",
           (unsigned long)(get_arch_num() % 100UL),
           (unsigned long)(get_free_ram() / 1024UL),
           bsz ? OTA_BOOT_PATH : "none",
           (unsigned long)(bsz / 1024UL));
    puts("  Host : python3 scripts/crisp-ota.py app <name> | apps | os | update");
    puts("  Waiting for updates (press Ctrl-C to stop)...");

    for (;;) {
        for (int burst = 0; burst < 8 && sock_poll(ufd, 0) > 0; burst++)
            poll_udp_discovery(ufd, ip_str);

        if (sock_poll(lfd, 0) > 0) {
            struct sockaddr_in peer;
            socklen_t plen = sizeof(peer);
            int cfd = accept(lfd, (struct sockaddr *)&peer, &plen);
            if (cfd >= 0) {
                char pip[16];
                net_format_ip(peer.sin_addr.s_addr, pip, sizeof(pip));
                printf("[session] connected from %s\n", pip);
                handle_tcp_session(cfd);
                close(cfd);
                puts("[session] closed.");
            }
        }
        sleep_ticks(1);
    }

    close(lfd);
    close(ufd);
    return 0;
}
