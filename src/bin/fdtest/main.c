/* /bin/fdtest — floppy drive diagnostics */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <crisp_disk.h>
#include <crisp_help.h>

static int g_drive;

static const char *const g_sense_names[16] = {
    "DIRTN", "CSTIN", "STEP", "WRTPRT", "MOTORON", "TK0", "SWITCHED", "TACH",
    "RDDATA0", "RDDATA1", "SUPERDR", "MFMMODE", "SIDES", "READY", "INSTALLED", "PRESENT"
};

static const char *const g_stat_names[27] = {
    "senses", "motor_starts", "ready_timeouts", "steps", "seek_errors", "recals",
    "passes", "read_retries", "no_data", "no_mark", "missed", "bad_header",
    "bad_gcr", "bad_sum", "bad_trailer", "wrong_track", "read_errors",
    "blank_tracks", "writes", "write_stalls", "underruns", "verify_fails",
    "write_errors", "ejects", "eject_errors", "spare_polls", "spare_bytes"
};

static const char *const g_fail_names[9] = {
    "none", "seek", "read", "blank", "write", "verify", "eject", "write-protected", "no-disk"
};

static const char *const g_media_names[8] = {
    "no-drive", "empty", "pending", "mounted", "blank", "error", "unmounted", "busy"
};

static int usage(void)
{
    puts("usage: fdtest [-d 0|1] <command>");
    puts("  status                  drive state and sense lines");
    puts("  stats | reset           show or clear error counters");
    puts("  sense [count] [ms]      poll for a disk repeatedly");
    puts("  seek <track>            move the head");
    puts("  read <track> [side]     read one track");
    puts("  scan [first] [last]     read a range of tracks on both sides");
    puts("  write <track> <side> --erase   overwrite a track with a test pattern");
    puts("  eject [-f]              eject the disk");
    puts("  stop                    stop the motor");
    puts("  auto [on|off]           desktop automount until reboot");
    puts("  mount                   try to mount the disk now");
    puts("  cmp <a> <b>             compare two files");
    return 1;
}

static int diag(fd_diag_t *q, int op, void *out)
{
    q->op = (uint8_t)op;
    q->drive = (uint8_t)g_drive;
    if (disk_fddiag(q, out) != 0) {
        puts("fdtest: error: diagnostics unavailable");
        exit(1);
    }
    return q->rc;
}

static int simple(int op)
{
    fd_diag_t q;
    memset(&q, 0, sizeof(q));
    return diag(&q, op, NULL);
}

static const char *rc_name(int rc)
{
    switch (rc) {
    case 0:  return "ok";
    case -2: return "no-disk";
    case -3: return "no-mac-format";
    case -4: return "write-protected";
    default: return "io-error";
    }
}

static int cmd_status(void)
{
    fd_diag_t q;
    fd_status_t s;
    disk_poll_t p;
    int i;

    memset(&q, 0, sizeof(q));
    diag(&q, FDDIAG_STATUS, &s);
    printf("fd%d: %s\n", g_drive, s.installed ? "installed" : "not installed");
    printf("iwm mode=0x%02x rom=0x%02x via ora=0x%02x ddra=0x%02x radius=%u\n",
           s.iwm_mode, s.rom_mode, s.via_ora, s.via_ddra, s.radius);
    printf("disk=%s protected=%u motor=%u track=%d dirty=%u generation=%lu\n",
           s.disk_in ? "in" : "out", s.write_protected, s.motor_on, s.track,
           s.dirty, (unsigned long)s.generation);
    printf("sense=0x%04x (raw, 0 = active)\n", s.sense);
    for (i = 0; i < 16; i++)
        printf("  %X %-9s %u%s", i, g_sense_names[i], (s.sense >> i) & 1U,
               (i & 3) == 3 ? "\n" : "");
    memset(&q, 0, sizeof(q));
    q.arg = 2;
    diag(&q, FDDIAG_AUTO, NULL);
    if (disk_poll(g_drive, &p, DISK_POLL_QUERY) == 0)
        printf("automount=%s media=%s %s\n", q.result ? "on" : "off",
               g_media_names[p.state & 7], p.path);
    return 0;
}

static int cmd_stats(void)
{
    fd_diag_t q;
    fd_stats_t s;
    uint32_t v[27];
    int i;

    memset(&q, 0, sizeof(q));
    diag(&q, FDDIAG_STATS, &s);
    memcpy(v, &s, sizeof(v));
    for (i = 0; i < 27; i++)
        printf("%-15s %8lu%s", g_stat_names[i], (unsigned long)v[i],
               (i % 3) == 2 ? "\n" : "  ");
    printf("last_failure=%s track=%ld side=%ld\n",
           g_fail_names[(s.fail_kind >= 0 && s.fail_kind < 9) ? s.fail_kind : 0],
           (long)s.fail_track, (long)s.fail_side);
    if (s.wrong_track)
        printf("last_wrong_header track=%ld side=%ld\n",
               (long)s.seen_track, (long)s.seen_side);
    return 0;
}

static int cmd_sense(int count, int ms)
{
    fd_diag_t q;
    int i, in = 0;

    for (i = 0; i < count; i++) {
        memset(&q, 0, sizeof(q));
        q.arg = 1;
        if (diag(&q, FDDIAG_SENSE, NULL) != 0) {
            puts("fdtest: error: no such drive");
            return 1;
        }
        in += (int)q.result;
        if (ms > 0 && i + 1 < count)
            usleep((uint32_t)ms * 1000U);
    }
    printf("sense: %d samples, disk seen %d times\n", count, in);
    return 0;
}

static int num_sectors(uint32_t mask)
{
    int n = 0;
    for (; mask; mask >>= 1)
        n += (int)(mask & 1U);
    return n;
}

static int track_op(fd_diag_t *q, int op, int trk, int side, int verbose)
{
    int i, rc;

    memset(q, 0, sizeof(*q));
    q->track = (uint8_t)trk;
    q->side = (uint8_t)side;
    if (op == FDDIAG_WRITE)
        q->arg = FDDIAG_WRITE_KEY;
    rc = diag(q, op, NULL);
    if (rc != 0 && q->result == 0xFFFFFFFFUL) {
        puts("fdtest: error: unmount the disk first");
        return rc;
    }
    printf("t%02d.%d %s %d/%u fmt=%02x crc=%08lx ticks=%lu\n", trk, side, rc_name(rc),
           num_sectors(q->result), q->sectors, q->format,
           (unsigned long)q->crc, (unsigned long)q->ticks);
    if (verbose && (q->result & 1U)) {
        printf("  mask=%03lx head=", (unsigned long)q->result);
        for (i = 0; i < 16; i++)
            printf("%02x", q->head[i]);
        printf("\n");
    }
    return rc;
}

static int cmd_scan(int first, int last)
{
    fd_diag_t q;
    uint32_t sum = 0;
    int t, side, rc, good = 0, bad = 0;

    for (t = first; t <= last; t++) {
        for (side = 0; side < 2; side++) {
            rc = track_op(&q, FDDIAG_READ, t, side, 0);
            if (rc == 0) {
                good++;
                sum = ((sum << 5) | (sum >> 27)) ^ q.crc;
            } else {
                bad++;
                if (rc == -2 || (rc == -3 && good == 0 && bad >= 4))
                    goto done;
            }
        }
    }
done:
    printf("scan: %d ok, %d failed, sum=%08lx\n", good, bad, (unsigned long)sum);
    return bad ? 1 : 0;
}

static int fill(int fd, char *buf, int cap)
{
    int n = 0, r;
    while (n < cap && (r = (int)read(fd, buf + n, (size_t)(cap - n))) > 0)
        n += r;
    return n;
}

static int cmd_cmp(const char *a, const char *b)
{
    static char ba[512], bb[512];
    int fa = open(a, O_RDONLY), fb = open(b, O_RDONLY);
    unsigned long total = 0;

    if (fa < 0 || fb < 0) {
        puts("cmp: cannot open file");
        return 1;
    }
    for (;;) {
        int na = fill(fa, ba, sizeof(ba)), nb = fill(fb, bb, sizeof(bb));
        if (na != nb || memcmp(ba, bb, (size_t)na)) {
            printf("cmp: DIFFER near byte %lu\n", total);
            return 1;
        }
        if (!na)
            break;
        total += (unsigned long)na;
    }
    close(fa);
    close(fb);
    printf("cmp: same (%lu bytes)\n", total);
    return 0;
}

static int track_arg(const char *s)
{
    int t = atoi(s);
    if (s[0] < '0' || s[0] > '9' || t > 79) {
        puts("fdtest: error: track must be 0-79");
        exit(1);
    }
    return t;
}

static int side_arg(const char *s)
{
    if (strcmp(s, "0") && strcmp(s, "1")) {
        puts("fdtest: error: side must be 0 or 1");
        exit(1);
    }
    return s[0] - '0';
}

int main(int argc, char **argv)
{
    fd_diag_t q;
    const char *c;
    int rc;

    if (crisp_maybe_help(argc, argv, "fdtest"))
        return 0;
    if (argc >= 3 && !strcmp(argv[1], "-d")) {
        g_drive = side_arg(argv[2]);
        argv += 2;
        argc -= 2;
    }
    if (argc < 2)
        return usage();
    c = argv[1];
    memset(&q, 0, sizeof(q));

    if (!strcmp(c, "status"))
        return cmd_status();
    if (!strcmp(c, "stats"))
        return cmd_stats();
    if (!strcmp(c, "reset")) {
        simple(FDDIAG_RESET);
        puts("counters cleared");
        return 0;
    }
    if (!strcmp(c, "stop")) {
        rc = simple(FDDIAG_MOTOROFF);
        printf("motor stopped: %s\n", rc_name(rc));
        return rc ? 1 : 0;
    }
    if (!strcmp(c, "sense"))
        return cmd_sense(argc > 2 ? atoi(argv[2]) : 20, argc > 3 ? atoi(argv[3]) : 250);
    if (!strcmp(c, "seek") && argc == 3) {
        q.track = (uint8_t)track_arg(argv[2]);
        rc = diag(&q, FDDIAG_SEEK, NULL);
        printf("seek %d: %s head=%ld ticks=%lu\n", q.track, rc_name(rc),
               (long)(int32_t)q.result, (unsigned long)q.ticks);
        return rc ? 1 : 0;
    }
    if (!strcmp(c, "read") && (argc == 3 || argc == 4))
        return track_op(&q, FDDIAG_READ, track_arg(argv[2]),
                        argc == 4 ? side_arg(argv[3]) : 0, 1) ? 1 : 0;
    if (!strcmp(c, "scan"))
        return cmd_scan(argc > 2 ? track_arg(argv[2]) : 0, argc > 3 ? track_arg(argv[3]) : 79);
    if (!strcmp(c, "write")) {
        if (argc != 5 || strcmp(argv[4], "--erase")) {
            puts("fdtest: error: this destroys data; use 'fdtest write <track> <side> --erase'");
            return 1;
        }
        return track_op(&q, FDDIAG_WRITE, track_arg(argv[2]), side_arg(argv[3]), 1) ? 1 : 0;
    }
    if (!strcmp(c, "eject")) {
        rc = disk_eject(g_drive ? "fd1" : "fd0", argc > 2 && !strcmp(argv[2], "-f"));
        printf("eject: %s\n", rc ? disk_eject_error(rc) : "ok");
        return rc ? 1 : 0;
    }
    if (!strcmp(c, "auto")) {
        q.arg = 2;
        if (argc > 2) {
            if (!strcmp(argv[2], "on"))
                q.arg = 1;
            else if (!strcmp(argv[2], "off"))
                q.arg = 0;
            else
                return usage();
        }
        diag(&q, FDDIAG_AUTO, NULL);
        printf("automount=%s\n", q.result ? "on" : "off");
        return 0;
    }
    if (!strcmp(c, "cmp") && argc == 4)
        return cmd_cmp(argv[2], argv[3]);
    if (!strcmp(c, "mount")) {
        disk_poll_t p;
        if (disk_poll(g_drive, &p, DISK_POLL_RETRY) != 0)
            return 1;
        printf("mount: %s %s\n", g_media_names[p.state & 7], p.path);
        return p.state == DISK_MEDIA_MOUNTED ? 0 : 1;
    }
    return usage();
}
