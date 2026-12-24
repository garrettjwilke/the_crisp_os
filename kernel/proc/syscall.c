/*
 * the crisp kernel — TRAP #0 Unix syscall dispatcher
 */
#include "crisp.h"
#include "syscall.h"
#include "proc.h"
#include "vfs.h"
#include "kalloc.h"
#include "kstring.h"

int32_t syscall_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a4;

    switch (num) {
    case SYS_EXIT:
        proc_exit((int)a1);
        return 0;

    case SYS_READ: {
        int fd = (int)a1;
        char *buf = (char *)(uintptr_t)a2;
        uint32_t len = a3;
        if (fd == STDIN_FD) {
            if (len == 0)
                return 0;
            buf[0] = kbd_getc();
            return 1;
        }
        if (fd >= 3)
            return vfs_read(fd - 3, buf, len);
        return -1;
    }

    case SYS_WRITE: {
        int fd = (int)a1;
        const char *buf = (const char *)(uintptr_t)a2;
        uint32_t len = a3;
        if (fd == STDOUT_FD || fd == STDERR_FD) {
            for (uint32_t i = 0; i < len; i++)
                kputc(buf[i]);
            return (int32_t)len;
        }
        if (fd >= 3)
            return vfs_write(fd - 3, buf, len);
        return -1;
    }

    case SYS_OPEN: {
        int vfd = vfs_open((const char *)(uintptr_t)a1, (int)a2);
        return (vfd >= 0) ? (vfd + 3) : -1;
    }

    case SYS_CLOSE: {
        int fd = (int)a1;
        return (fd >= 3) ? vfs_close(fd - 3) : -1;
    }

    case SYS_LSEEK: {
        int fd = (int)a1;
        return (fd >= 3) ? vfs_lseek(fd - 3, (int32_t)a2, (int)a3) : -1;
    }

    case SYS_STAT:
        return vfs_stat((const char *)(uintptr_t)a1, (vfs_stat_t *)(uintptr_t)a2);

    case SYS_READDIR:
        return vfs_readdir((const char *)(uintptr_t)a1, a2, (vfs_dirent_t *)(uintptr_t)a3);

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
        return proc_current() ? (int32_t)proc_current()->pid : 0;

    case SYS_YIELD:
        proc_yield();
        return 0;

    case SYS_SLEEP:
        proc_sleep_ticks(a1);
        return 0;

    case SYS_TICKS:
        return (int32_t)via_get_ticks();

    case SYS_MALLOC:
        return (int32_t)(uintptr_t)kmalloc(a1);

    case SYS_FREE:
        kfree((void *)(uintptr_t)a1);
        return 0;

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
        return proc_spawn((const char *)(uintptr_t)a1, (int)a2,
                          (char **)(uintptr_t)a3, a4 != 0);

    default:
        return -1;
    }
}
