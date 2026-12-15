/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_IO_H
#define SFP_IO_H

#include "base/base.h"
#include <poll.h>

int sio_open(const char *path);                           /* O_RDWR (stock: open(path, O_RDWR, 0644)) */
int sio_close(int fd);
int sio_ioctl(int fd, u32 req, void *arg);
int sio_reboot(const char *why);
int sio_handover(const char *fields, int wait_ms);
void sio_reap(void);
/* poll(2) over fds. timeout_ms -1 = forever. */
int sio_poll(struct pollfd *fds, u32 n, int timeout_ms);
/* write a small text file (sysfs), no shell: 0 or -errno */
int sio_write_file(const char *path, const char *text);
#define SFP_VPE1_STATS_PATH "/proc/driver/sfp_i2c/stats"
long sio_read_vpe1_stats(char *buf, u32 cap);
#define SFP_CHIP_A0_PATH "/proc/driver/sfp_i2c/chip_a0"
long sio_read_chip_a0(u8 *buf, u32 cap);
long sio_write_chip_a0(const u8 *img, u32 len);
int sio_chip_a0_writable(void);

#endif
