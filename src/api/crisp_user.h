/*
 * the crisp OS — convenience header combining POSIX headers + crisp extensions
 */
#ifndef THE_CRISP_USER_H
#define THE_CRISP_USER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <dirent.h>
#include "syscall.h"
#include "crisp_config.h"
#include "crisp_net.h"
#include "crisp_tui.h"
#include "crisp_tty.h"
#include "crisp_gui.h"

void     yield(void);
void     sleep_ticks(uint32_t ticks);
uint32_t get_ticks(void);
int      meminfo(sys_meminfo_t *out);
int      crisp_proc_list(sys_procinfo_t *out, int max);
void     crisp_reboot(void);
void     crisp_poweroff(void);

#endif /* THE_CRISP_USER_H */
