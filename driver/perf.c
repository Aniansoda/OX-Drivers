/* perf.c —— do_vfs_ioctl 硬件断点与 fd 下发 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>
#include <linux/sched.h>
#include <linux/uaccess.h>
#include <linux/fs.h>
#include <linux/anon_inodes.h>
#include <linux/delay.h>
#include <linux/file.h>
#include <linux/fdtable.h>

#include "comm.h"
#include "compat.h"
#include "perf.h"
#include "sym.h"

#define OX_PERF_CPUS 8

static struct perf_event *ox_events[OX_PERF_CPUS];

static int ox_make_fd(void)
{
#if OX_USE_ANON_GETFILE
	struct file *file;
	int fd;

	fd = get_unused_fd_flags(O_RDWR);
	if (fd < 0)
		return fd;

	file = anon_inode_getfile("ox", &ox_fops, NULL, O_RDWR);
	if (IS_ERR(file))
	{
		put_unused_fd(fd);
		return PTR_ERR(file);
	}

	fd_install(fd, file);
	return fd;
#else
	return OX_ANON_FD("ox", &ox_fops, NULL, O_RDWR);
#endif
}

void ox_perf_handler(struct perf_event *event, struct perf_sample_data *data,
		     struct pt_regs *regs)
{
	OX_FD_REQ req;
	void __user *uptr;
	int fd;

	if (ox_msg == 1)
	{
		perf_event_disable(event);
		perf_event_release_kernel(event);
	}

	if (regs->regs[2] != OX_FD_MAGIC)
		return;

	uptr = (void __user *)regs->regs[3];
	if (!OX_ACCESS_OK(VERIFY_WRITE, uptr, sizeof(req)))
		return;
	if (copy_from_user(&req, uptr, sizeof(req)))
		return;

	fd = ox_make_fd();
	ox_fd = fd;
	if (fd < 0)
		return;

	req.fd = fd;
	if (copy_to_user(uptr, &req, sizeof(req)))
		return;

	ox_msg = 1;
	perf_event_disable(event);
	perf_event_release_kernel(event);
}

int ox_perf_install(void)
{
	struct perf_event_attr attr;
	struct perf_event *ev;
	int i;
	int ok = 0;

	if (!ox_do_vfs_ioctl)
		return -EINVAL;

	memset(&attr, 0, sizeof(attr));
	attr.type = PERF_TYPE_BREAKPOINT;
	attr.size = sizeof(attr);
	attr.sample_period = 1;
	attr.bp_type = HW_BREAKPOINT_X;
	attr.bp_addr = ox_do_vfs_ioctl;
	attr.bp_len = sizeof(long);
	attr.disabled = 0;
	attr.exclude_kernel = 0;
	attr.exclude_hv = 0;

	for (i = 0; i < OX_PERF_CPUS; i++)
	{
		ev = OX_PERF_CREATE(&attr, i, NULL, ox_perf_handler);
		if (IS_ERR(ev))
			continue;

		ox_events[i] = ev;
		perf_event_enable(ev);
		ok++;
		msleep(100);

		if (ox_msg)
			break;
	}

	return ok ? 0 : -ENODEV;
}

void ox_perf_remove(void)
{
	int i;

	for (i = 0; i < OX_PERF_CPUS; i++)
	{
		if (!ox_events[i])
			continue;
		perf_event_disable(ox_events[i]);
		perf_event_release_kernel(ox_events[i]);
		ox_events[i] = NULL;
	}
}
