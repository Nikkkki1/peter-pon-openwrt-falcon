/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_misc.h"
#include "omcid_oltreq.h"
#include "io/io.h"
#include "proc/proc.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison io_write_all io_write_str io_pwrite_all io_replace_file proc_spawn proc_capture
#pragma GCC poison omci_api_issue omci_api_issue_optic omci_api_issue_fd dev_issue dev_ctl
#pragma GCC poison env_set reboot

/* attribute layout (DATA, omcid_me_misc.c ord_attrs = the model): 1 Command format 1 B @0, 2 Command 25 B @1 */
#define RDEBUG_OFF_FMT 0u
#define RDEBUG_OFF_CMD 1u
#define RDEBUG_CMD_LEN 25u

enum omci_result omcid_rdebug_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp)
{
	enum omci_result r = dp_set(ctx, mib, me, req, rsp);
	u16 mask = req->content_len >= 2 ? (u16)((u16)req->content[0] << 8 | req->content[1]) : 0u;
	/* recorded whatever the answer (the OLT asked): the values as stored after the Set */
	omcid_oltreq_rdebug(me->instance, mask, me->data[RDEBUG_OFF_FMT], me->data + RDEBUG_OFF_CMD, (u8)r);
	return r;
}
