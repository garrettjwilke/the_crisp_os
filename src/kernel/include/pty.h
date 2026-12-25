/*
 * the crisp kernel — pseudo-terminal pairs for GUI Terminal
 */
#ifndef THE_CRISP_PTY_H
#define THE_CRISP_PTY_H

#include <stdint.h>

#define PTY_MAX 4

void pty_init(void);
int  pty_open_master(void);          /* returns pty index, or -1 */
int  pty_open_slave(int idx);
void pty_ref(int idx, int master);
void pty_unref(int idx, int master);
int  pty_master_read(int idx, void *buf, uint32_t len);
int  pty_master_write(int idx, const void *buf, uint32_t len);
int  pty_slave_read(int idx, void *buf, uint32_t len);
int  pty_slave_write(int idx, const void *buf, uint32_t len);
int  pty_ioctl(int idx, int master, uint32_t req, uint32_t arg);
int  pty_index_from_name(const char *rel);

#endif
