/* the crisp OS — POSIX <unistd.h> */
#ifndef _CRISP_UNISTD_H
#define _CRISP_UNISTD_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t ssize_t;
typedef int32_t off_t;
typedef int32_t pid_t;

#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

ssize_t  read(int fd, void *buf, size_t count);
ssize_t  write(int fd, const void *buf, size_t count);
int      close(int fd);
off_t    lseek(int fd, off_t offset, int whence);
ssize_t  pread(int fd, void *buf, size_t count, off_t offset);
int      pipe(int fds[2]);
int      dup(int fd);
int      dup2(int oldfd, int newfd);
int      unlink(const char *pathname);
int      rmdir(const char *pathname);
int      chdir(const char *path);
char    *getcwd(char *buf, size_t size);
pid_t    getpid(void);
unsigned sleep(unsigned seconds);
int      usleep(uint32_t usec);
int      isatty(int fd);
void     _exit(int status);
int      symlink(const char *target, const char *linkpath);
int      readlink(const char *path, char *buf, size_t cap);
int      rename(const char *oldpath, const char *newpath);
int      ftruncate(int fd, off_t length);
ssize_t  getrandom(void *buf, size_t len, unsigned int flags);

/* the crisp spawn helpers (no-MMU POSIX replacement for fork+exec) */
int      crisp_spawn(const char *path, int argc, char **argv, int wait);
int      crisp_spawn_detached(const char *path, int argc, char **argv);
int      crisp_spawnp(const char *file, int argc, char **argv, int wait);
int      crisp_spawn_stdio(const char *path, int argc, char **argv, int wait,
                           int in_fd, int out_fd, int err_fd);

#endif
