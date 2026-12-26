/*
 * Compat shim adding POSIX access()/R_OK for ports/nugsurf/src/http.c.
 */
#ifndef CRISP_BROWSER_COMPAT_UNISTD_H
#define CRISP_BROWSER_COMPAT_UNISTD_H

#include_next <unistd.h>
#include <sys/stat.h>

#ifndef F_OK
#define F_OK 0
#endif
#ifndef R_OK
#define R_OK 4
#endif
#ifndef W_OK
#define W_OK 2
#endif

static inline int access(const char *path, int mode)
{
    struct stat st;
    (void)mode;
    return (path && stat(path, &st) == 0) ? 0 : -1;
}

#endif /* CRISP_BROWSER_COMPAT_UNISTD_H */
