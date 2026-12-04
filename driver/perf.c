/* perf.c —— do_vfs_ioctl 硬件断点与 fd 下发 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>
#include <linux/sched.h>
#include <linux/uaccess.h>
#include <linux/fs.h>
#include <linux/anon_inodes.h>
#include <linux/file.h>
#include <linux/fdtable.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/atomic.h>

#include "comm.h"
#include "compat.h"
#include "perf.h"
#include "sym.h"

#define OX_PERF_CPUS 8

static struct perf_event *ox_events[OX_PERF_CPUS];

static int ox_perf_enable = 1;
module_param(ox_perf_enable, int, 0644);
MODULE_PARM_DESC(ox_perf_enable, "1=安装 do_vfs_ioctl 断点(默认)");

static int ox_perf_cpus = OX_PERF_CPUS;
module_param(ox_perf_cpus, int, 0644);
MODULE_PARM_DESC(ox_perf_cpus, "安装断点的 CPU 数量(默认 8)");

static atomic_t ox_fd_done = ATOMIC_INIT(0);

static void ox_deliver_fd(struct work_struct *w);

static DECLARE_WORK(ox_fd_work, ox_deliver_fd);

static u64 ox_req_addr;

static int ox_make_fd(void)
{
#if OX_USE_ANON_GETFILE
	struct file *file;
	int fd;

	fd = get_unused_fd_flags(O_RDWR);
	if (fd < 0)
		return fd;

	file = anon_inode_getfile("ox", &ox_fops, NULL, O_RDWR);
	if (IS_ERR(file)) {
		put_unused_fd(fd);
		return PTR_ERR(file);
	}

	fd_install(fd, file);
	return fd;
#else
	return OX_ANON_FD("ox", &ox_fops, NULL, O_RDWR);
#endif
}

static void ox_deliver_fd(struct work_struct *w)
{
	OX_FD_REQ req;
	void __user *uptr = (void __user *)ox_req_addr;
	int fd;

	memset(&req, 0, sizeof(req));
	req.fd = -1;

	fd = ox_make_fd();
	ox_fd = fd;
	if (fd < 0)
		return;

	req.fd = fd;
	if (copy_to_user(uptr, &req, sizeof(req)))
		return;

	ox_msg = 1;
}

void ox_perf_handler(struct perf_event *event, struct perf_sample_data *data,
		     struct pt_regs *regs)
{
	if (atomic_read(&ox_fd_done))
		return;

	if (regs->regs[2] != OX_FD_MAGIC)
		return;

	if (!OX_ACCESS_OK(VERIFY_WRITE, (void __user *)regs->regs[3],
			  sizeof(OX_FD_REQ)))
		return;

	if (!atomic_cmpxchg(&ox_fd_done, 0, 1)) {
		ox_req_addr = regs->regs[3];
		schedule_work(&ox_fd_work);
		perf_event_disable(event);
	}
}

int ox_perf_install(void)
{
	struct perf_event_attr attr;
	struct perf_event *ev;
	int i;
	int ok = 0;
	int limit;

	if (!ox_perf_enable)
		return -EOPNOTSUPP;
	if (!ox_do_vfs_ioctl)
		return -EINVAL;

	limit = ox_perf_cpus;
	if (limit <= 0)
		return -EINVAL;
	if (limit > OX_PERF_CPUS)
		limit = OX_PERF_CPUS;

	memset(&attr, 0, sizeof(attr));
	attr.type = PERF_TYPE_BREAKPOINT;
	attr.size = sizeof(attr);
	attr.sample_period = 1;
	attr.bp_type = HW_BREAKPOINT_X;
	attr.bp_addr = ox_do_vfs_ioctl;
	attr.bp_len = 4;
	attr.disabled = 0;
	attr.exclude_kernel = 0;
	attr.exclude_hv = 0;

	for (i = 0; i < limit; i++) {
		ev = OX_PERF_CREATE(&attr, i, NULL, ox_perf_handler);
		if (IS_ERR(ev))
			continue;

		if (perf_event_enable(ev)) {
			perf_event_release_kernel(ev);
			continue;
		}

		ox_events[i] = ev;
		ok++;
		msleep(20);
	}

	return ok ? 0 : -ENODEV;
}

void ox_perf_remove(void)
{
	int i;

	cancel_work_sync(&ox_fd_work);

	for (i = 0; i < OX_PERF_CPUS; i++) {
		if (!ox_events[i])
			continue;
		perf_event_disable(ox_events[i]);
		perf_event_release_kernel(ox_events[i]);
		ox_events[i] = NULL;
	}
}