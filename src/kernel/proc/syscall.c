/*
 * the crisp kernel — TRAP #0 Unix/POSIX syscall dispatcher
 */
#include "crisp.h"
#include "syscall.h"
#include "proc.h"
#include "env.h"
#include "radius.h"
#include "vfs.h"
#include "kalloc.h"
#include "kstring.h"
#include "net.h"
#include "netif.h"
#include "rand.h"
#include "pty.h"
#include "blk.h"
#include "disk.h"

/* Transitional hooks used by the in-kernel shell until /bin/sh takes over. */
static const char *g_hook_in_buf;
static uint32_t    g_hook_in_len;
static uint32_t    g_hook_in_pos;
static char       *g_hook_out_buf;
static uint32_t   *g_hook_out_len;
static uint32_t    g_hook_out_cap;
static int         g_hook_redir_vfd = -1;

void syscall_set_stdio(const char *in_buf, uint32_t in_len,
                       char *out_buf, uint32_t *out_len, uint32_t out_cap,
                       int redir_vfd)
{
    g_hook_in_buf    = in_buf;
    g_hook_in_len    = in_len;
    g_hook_in_pos    = 0;
    g_hook_out_buf   = out_buf;
    g_hook_out_len   = out_len;
    g_hook_out_cap   = out_cap;
    g_hook_redir_vfd = redir_vfd;
}

void syscall_clear_stdio(void)
{
    g_hook_in_buf    = NULL;
    g_hook_in_len    = 0;
    g_hook_in_pos    = 0;
    g_hook_out_buf   = NULL;
    g_hook_out_len   = NULL;
    g_hook_out_cap   = 0;
    g_hook_redir_vfd = -1;
}

static int sock_fd_of(int user_fd)
{
    proc_fd_t *f = fd_get(proc_current(), user_fd);
    if (!f || f->kind != FD_SOCK)
        return -1;
    return f->obj;
}

int32_t syscall_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    proc_t *cur = proc_current();

    switch (num) {
    case SYS_EXIT:
        proc_exit((int)a1);
        return 0;

    case SYS_READ: {
        int fd = (int)a1;
        char *buf = (char *)(uintptr_t)a2;
        uint32_t len = a3;
        proc_fd_t *f = fd_get(cur, fd);
        if (!f || !f->rd)
            return -1;
        if (f->kind == FD_TTY) {
            if (g_hook_in_buf) {
                uint32_t avail = g_hook_in_len - g_hook_in_pos;
                uint32_t n = (len < avail) ? len : avail;
                if (n > 0) {
                    kmemcpy(buf, g_hook_in_buf + g_hook_in_pos, n);
                    g_hook_in_pos += n;
                }
                return (int32_t)n;
            }
            return tty_read(buf, len);
        }
        if (f->kind == FD_PTYM)
            return pty_master_read(f->obj, buf, len);
        if (f->kind == FD_PTYS)
            return pty_slave_read(f->obj, buf, len);
        if (f->kind == FD_PIPE)
            return pipe_read(f->obj, buf, len);
        if (f->kind == FD_SOCK)
            return sock_read_fd(f->obj, buf, len);
        if (f->kind == FD_FILE)
            return vfs_read(f->obj, buf, len);
        return -1;
    }

    case SYS_WRITE: {
        int fd = (int)a1;
        const char *buf = (const char *)(uintptr_t)a2;
        uint32_t len = a3;
        proc_fd_t *f = fd_get(cur, fd);
        if (!f || !f->wr)
            return -1;
        if (f->kind == FD_TTY) {
            if (fd == STDOUT_FD && g_hook_out_buf && g_hook_out_len) {
                uint32_t avail = g_hook_out_cap - *g_hook_out_len;
                uint32_t n = (len < avail) ? len : avail;
                kmemcpy(g_hook_out_buf + *g_hook_out_len, buf, n);
                *g_hook_out_len += n;
                return (int32_t)len;
            }
            if (fd == STDOUT_FD && g_hook_redir_vfd >= 0)
                return vfs_write(g_hook_redir_vfd, buf, len);
            fb_console_write(buf, len);
            return (int32_t)len;
        }
        if (f->kind == FD_PTYM)
            return pty_master_write(f->obj, buf, len);
        if (f->kind == FD_PTYS)
            return pty_slave_write(f->obj, buf, len);
        if (f->kind == FD_PIPE)
            return pipe_write(f->obj, buf, len);
        if (f->kind == FD_SOCK)
            return sock_write_fd(f->obj, buf, len);
        if (f->kind == FD_FILE)
            return vfs_write(f->obj, buf, len);
        return -1;
    }

    case SYS_OPEN: {
        const char *path = (const char *)(uintptr_t)a1;
        int flags = (int)a2;
        int rd = ((flags & 3) != O_WRONLY);
        int wr = ((flags & 3) != O_RDONLY);
        if (path && (kstrcmp(path, "/dev/ptmx") == 0)) {
            int idx = pty_open_master();
            int ufd;
            if (idx < 0)
                return -1;
            ufd = fd_alloc(cur, FD_PTYM, (int16_t)idx, 1, 1, 0);
            if (ufd < 0) {
                pty_unref(idx, 1);
                return -1;
            }
            return ufd;
        }
        if (path && kstrncmp(path, "/dev/pts/", 9) == 0) {
            int idx = pty_index_from_name(path + 5);
            int ufd;
            if (idx < 0 || pty_open_slave(idx) != 0)
                return -1;
            ufd = fd_alloc(cur, FD_PTYS, (int16_t)idx, 1, 1, 0);
            if (ufd < 0) {
                pty_unref(idx, 0);
                return -1;
            }
            return ufd;
        }
        {
            int vfd = vfs_open(path, flags);
            int ufd;
            if (vfd < 0)
                return -1;
            ufd = fd_alloc(cur, FD_FILE, (int16_t)vfd, rd, wr, 0);
            if (ufd < 0) {
                vfs_close(vfd);
                return -1;
            }
            return ufd;
        }
    }

    case SYS_CLOSE:
        return fd_close(cur, (int)a1);

    case SYS_LSEEK: {
        proc_fd_t *f = fd_get(cur, (int)a1);
        if (!f || f->kind != FD_FILE)
            return -1;
        return vfs_lseek(f->obj, (int32_t)a2, (int)a3);
    }

    case SYS_FTRUNCATE: {
        proc_fd_t *f = fd_get(cur, (int)a1);
        if (!f || f->kind != FD_FILE)
            return -1;
        return vfs_ftruncate(f->obj, a2);
    }

    case SYS_STAT:
        return vfs_stat((const char *)(uintptr_t)a1, (vfs_stat_t *)(uintptr_t)a2);

    case SYS_READDIR:
        return vfs_readdir((const char *)(uintptr_t)a1, a2, (vfs_dirent_t *)(uintptr_t)a3);

    case SYS_GETDENTS:
        return vfs_readdir_batch((const char *)(uintptr_t)a1, a2,
                                 (vfs_dirent_t *)(uintptr_t)a3, a4);

    case SYS_MKDIR:
        return vfs_mkdir((const char *)(uintptr_t)a1);

    case SYS_UNLINK:
        return vfs_unlink((const char *)(uintptr_t)a1);

    case SYS_GETCWD: {
        char *dst = (char *)(uintptr_t)a1;
        uint32_t cap = a2;
        if (!dst || cap == 0)
            return -1;
        kstrncpy(dst, vfs_getcwd(), cap - 1);
        dst[cap - 1] = '\0';
        return (int32_t)kstrlen(dst);
    }

    case SYS_CHDIR:
        return vfs_chdir((const char *)(uintptr_t)a1);

    case SYS_GETPID:
        return cur ? (int32_t)cur->pid : 0;

    case SYS_YIELD:
        proc_yield();
        return 0;

    case SYS_SLEEP:
        net_poll();
        proc_sleep_ticks(a1);
        net_poll();
        return 0;

    case SYS_TICKS:
        return (int32_t)via_get_ticks();

    case SYS_MALLOC: {
        uint16_t pid = cur ? cur->pid : 0;
        return (int32_t)(uintptr_t)kmalloc_pid(a1, pid);
    }

    case SYS_FREE:
        kfree((void *)(uintptr_t)a1);
        return 0;

    case SYS_REALLOC: {
        uint16_t pid = cur ? cur->pid : 0;
        return (int32_t)(uintptr_t)krealloc_pid((void *)(uintptr_t)a1, a2, pid);
    }

    case SYS_MEMINFO: {
        sys_meminfo_t *mi = (sys_meminfo_t *)(uintptr_t)a1;
        if (!mi)
            return -1;
        kalloc_stats_t st;
        kalloc_get_stats(&st);
        mi->total_bytes = st.total_bytes;
        mi->used_bytes  = st.used_bytes;
        mi->free_bytes  = st.free_bytes;
        mi->alloc_count = st.alloc_count;
        return 0;
    }

    case SYS_SPAWN:
        if (a4 == 2U)
            return proc_spawn_orphan((const char *)(uintptr_t)a1, (int)a2,
                                     (char **)(uintptr_t)a3);
        return proc_spawn((const char *)(uintptr_t)a1, (int)a2,
                          (char **)(uintptr_t)a3, a4 != 0);

    case SYS_SPAWNFD: {
        const sys_spawnfd_t *rq = (const sys_spawnfd_t *)(uintptr_t)a1;
        if (!rq)
            return -1;
        return proc_spawn_stdio(rq->path, rq->argc, rq->argv, rq->wait != 0,
                                rq->in_fd, rq->out_fd, rq->err_fd);
    }

    case SYS_GETENV: {
        const char *val = env_get((const char *)(uintptr_t)a1);
        char *out = (char *)(uintptr_t)a2;
        uint32_t cap = a3;
        if (!val || !out || cap == 0)
            return -1;
        kstrncpy(out, val, cap - 1);
        out[cap - 1] = '\0';
        return (int32_t)kstrlen(out);
    }

    case SYS_SETENV:
        return env_set((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2);

    case SYS_UNSETENV:
        return env_unset((const char *)(uintptr_t)a1);

    case SYS_ENV_AT: {
        char *kout = (char *)(uintptr_t)a2;
        char *vout = (char *)(uintptr_t)a3;
        return env_at((int)a1, kout, ENV_KEY_MAX, vout, ENV_VAL_MAX);
    }

    case SYS_IOCTL: {
        proc_fd_t *f = fd_get(cur, (int)a1);
        if (f && f->kind == FD_PTYM)
            return pty_ioctl(f->obj, 1, a2, a3);
        if (f && f->kind == FD_PTYS)
            return pty_ioctl(f->obj, 0, a2, a3);
        return tty_ioctl(a2, a3);
    }

    case SYS_STATFS:
        return vfs_statfs((const char *)(uintptr_t)a1, (vfs_statfs_t *)(uintptr_t)a2);

    case SYS_MOUNT:
        return vfs_mount((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2,
                         (const char *)(uintptr_t)a3);

    case SYS_UMOUNT:
        return vfs_umount((const char *)(uintptr_t)a1);

    case SYS_REBOOT:
        mach_reboot();
        return 0;

    case SYS_POWEROFF:
        mach_poweroff();
        return 0;

    case SYS_GETRANDOM:
        if (!a1 || a2 == 0)
            return -1;
        krand_bytes((void *)(uintptr_t)a1, (size_t)a2);
        return (int32_t)a2;

    case SYS_PIPE:
        return pipe_create_fds((int *)(uintptr_t)a1);

    case SYS_HWINFO: {
        sys_hwinfo_t *hw = (sys_hwinfo_t *)(uintptr_t)a1;
        if (!hw) return -1;
        const boot_info_t *bi = (const boot_info_t *)BOOT_INFO_ADDR;
        kmemset(hw, 0, sizeof(*hw));
        hw->is_68020       = arch_is_68020() ? 1 : 0;
        hw->radius_present = radius_is_present() ? 1 : 0;
        hw->sram_active    = radius_sram_active() ? 1 : 0;
        hw->has_fpu        = radius_has_fpu() ? 1 : 0;
        hw->rom_version    = bi->rom_version;
        hw->memtop         = bi->memtop;
        kstrncpy(hw->board_name, radius_board_name(), sizeof(hw->board_name) - 1);
        kstrncpy(hw->rom_date, radius_rom_date(), sizeof(hw->rom_date) - 1);
        {
            blk_dev_t *root = blk_find("root");
            hw->boot_from_ramdisk = (root && root->ram_base) ? 1 : 0;
            hw->boot_from_floppy = hw->boot_from_ramdisk ? 1 : 0;
            hw->boot_menu_hotkey = (bi->magic == BOOT_INFO_MAGIC &&
                                    (bi->boot_flags & BOOT_FLAG_MENU)) ? 1 : 0;
        }
        return 0;
    }

    case SYS_CACHE_BENCH: {
        sys_cache_bench_t *cb = (sys_cache_bench_t *)(uintptr_t)a1;
        if (!cb) return -1;
        radius_run_cache_bench(cb);
        return 0;
    }

    case SYS_FPU_TEST: {
        sys_fpu_test_t *ft = (sys_fpu_test_t *)(uintptr_t)a1;
        if (!ft) return -1;
        radius_run_fpu_test(ft);
        return 0;
    }

    case SYS_SOCKET: {
        int sfd = sys_socket(a1, a2, a3);
        if (sfd < 0)
            return -1;
        int ufd = fd_alloc(cur, FD_SOCK, (int16_t)sfd, 1, 1, 0);
        if (ufd < 0) {
            sock_close_fd(sfd);
            return -1;
        }
        return ufd;
    }

    case SYS_CONNECT: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_connect((uint32_t)sfd, a2, a3);
    }

    case SYS_BIND: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_bind((uint32_t)sfd, a2, a3);
    }

    case SYS_LISTEN: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_listen((uint32_t)sfd, a2);
    }

    case SYS_ACCEPT: {
        int sfd = sock_fd_of((int)a1);
        if (sfd < 0)
            return -1;
        int ns = sys_accept((uint32_t)sfd, a2, a3);
        if (ns < 0)
            return -1;
        int ufd = fd_alloc(cur, FD_SOCK, (int16_t)ns, 1, 1, 0);
        if (ufd < 0) {
            sock_close_fd(ns);
            return -1;
        }
        return ufd;
    }

    case SYS_SENDTO: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_sendto((uint32_t)sfd, a2, a3, a4);
    }

    case SYS_RECVFROM: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_recvfrom((uint32_t)sfd, a2, a3, a4);
    }

    case SYS_SETSOCKOPT: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_setsockopt((uint32_t)sfd, a2, a3, a4);
    }

    case SYS_POLLSOCK: {
        int sfd = sock_fd_of((int)a1);
        return (sfd < 0) ? -1 : sys_pollsock((uint32_t)sfd, a2, a3);
    }

    case SYS_NETINFO:
        return sys_netinfo((sys_netif_info_t *)(uintptr_t)a1);

    case SYS_NETCFG:
        return sys_netcfg((const sys_netif_cfg_t *)(uintptr_t)a1);

    case SYS_NETDHCP:
        return sys_netdhcp(a1);

    case SYS_NETDNS:
        return sys_netdns((const char *)(uintptr_t)a1, (uint32_t *)(uintptr_t)a2);

    case SYS_WIFI_SCAN:
        return sys_wifi_scan((sys_wifi_ap_t *)(uintptr_t)a1, a2);

    case SYS_WIFI_JOIN:
        return sys_wifi_join((const sys_wifi_join_t *)(uintptr_t)a1);

    case SYS_WIFI_INFO:
        return sys_wifi_info((sys_wifi_ap_t *)(uintptr_t)a1);

    case SYS_NETSTATS:
        return sys_netstats((sys_netstats_t *)(uintptr_t)a1, a2);

    case SYS_DUP:
        return fd_dup(cur, (int)a1);

    case SYS_DUP2:
        return fd_dup2(cur, (int)a1, (int)a2);

    case SYS_WAIT: {
        int status = 0;
        int rc = proc_waitpid((int)a1, &status, (int)a3);
        if (rc >= 0 && a2)
            *(int *)(uintptr_t)a2 = status;
        return rc;
    }

    case SYS_KILL:
        return proc_deliver_signal((uint16_t)a1, (int)a2);

    case SYS_SIGNAL: {
        int sig = (int)a1;
        if (!cur || sig <= 0 || sig >= PROC_SIG_MAX)
            return -1;
        uint32_t prev = (uint32_t)(uintptr_t)cur->sig_handler[sig];
        cur->sig_handler[sig] = (void (*)(int))(uintptr_t)a2;
        return (int32_t)prev;
    }

    case SYS_RENAME:
        return vfs_rename((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2);

    case SYS_RMDIR:
        return vfs_rmdir((const char *)(uintptr_t)a1);

    case SYS_CHMOD:
        return vfs_chmod((const char *)(uintptr_t)a1, (uint16_t)a2);

    case SYS_SYMLINK:
        return vfs_symlink((const char *)(uintptr_t)a1, (const char *)(uintptr_t)a2);

    case SYS_READLINK:
        return vfs_readlink((const char *)(uintptr_t)a1, (char *)(uintptr_t)a2, a3);

    case SYS_TIME:
        return (int32_t)rtc_unix_time();

    case SYS_SETTIME:
        rtc_set_unix_time(a1);
        return 0;

    case SYS_ISATTY: {
        proc_fd_t *f = fd_get(cur, (int)a1);
        return (f && (f->kind == FD_TTY || f->kind == FD_PTYS || f->kind == FD_PTYM)) ? 1 : 0;
    }

    case SYS_PROCLIST: {
        char *dst = (char *)(uintptr_t)a1;
        uint32_t cap = a2;
        if (!dst || cap == 0)
            return -1;
        uint32_t pos = 0;
        for (int i = 0; i < PROC_MAX && pos + 1 < cap; i++) {
            proc_t *pr = proc_get(i);
            if (!pr || pr->state == PROC_UNUSED)
                continue;
            char line[64];
            int n = 0;
            /* pid name state */
            uint16_t pid = pr->pid;
            line[n++] = (char)('0' + (pid / 10) % 10);
            line[n++] = (char)('0' + pid % 10);
            line[n++] = ' ';
            for (int k = 0; pr->name[k] && n < 40; k++)
                line[n++] = pr->name[k];
            line[n++] = '\n';
            line[n] = '\0';
            for (int k = 0; k < n && pos + 1 < cap; k++)
                dst[pos++] = line[k];
        }
        dst[pos] = '\0';
        return (int32_t)pos;
    }

    case SYS_PROCTAB: {
        sys_procinfo_t *out = (sys_procinfo_t *)(uintptr_t)a1;
        int max = (int)a2;
        int n = 0;
        int i;
        if (!out || max <= 0)
            return -1;
        for (i = 0; i < PROC_MAX && n < max; i++) {
            proc_t *pr = proc_get(i);
            if (!pr || pr->state == PROC_UNUSED)
                continue;
            out[n].pid = pr->pid;
            out[n].ppid = pr->ppid;
            out[n].state = (uint8_t)pr->state;
            out[n].pad = 0;
            out[n].ticks = pr->ticks;
            out[n].ram = kalloc_pid_bytes(pr->pid);
            kstrncpy(out[n].name, pr->name, 15);
            out[n].name[15] = '\0';
            n++;
        }
        return n;
    }

    case SYS_MOUNTLIST: {
        char *dst = (char *)(uintptr_t)a1;
        uint32_t cap = a2;
        if (!dst || cap == 0)
            return -1;
        uint32_t pos = 0;
        for (int i = 0; i < VFS_MAX_MOUNTS && pos + 1 < cap; i++) {
            const vfs_mount_t *m = vfs_get_mount(i);
            if (!m)
                continue;
            const char *dev = m->dev ? m->dev->name : "none";
            const char *typ = (m->ops && m->ops->name) ? m->ops->name : "?";
            char line[96];
            uint32_t n = 0;
            for (const char *s = dev; *s && n + 1 < sizeof(line); s++)
                line[n++] = *s;
            if (n + 1 < sizeof(line)) line[n++] = ' ';
            for (const char *s = m->path; *s && n + 1 < sizeof(line); s++)
                line[n++] = *s;
            if (n + 1 < sizeof(line)) line[n++] = ' ';
            for (const char *s = typ; *s && n + 1 < sizeof(line); s++)
                line[n++] = *s;
            if (n + 1 < sizeof(line)) line[n++] = '\n';
            for (uint32_t k = 0; k < n && pos + 1 < cap; k++)
                dst[pos++] = line[k];
        }
        dst[pos] = '\0';
        return (int32_t)pos;
    }

    case SYS_DISKCTL:
        return disk_ctl(a1, a2, a3, a4);

    default:
        return -1;
    }
}
