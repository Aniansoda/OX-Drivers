/* perf.c —— do_vfs_ioctl 硬件断点与 fd 下发 */

#include "compat.h"

#if !OX_USE_KPROBE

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
#include <linux/workqueue.h>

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
static atomic_t ox_quiet = ATOMIC_INIT(0);

static void ox_quiet_fn(struct work_struct *w)
{
	int i;

	for (i = 0; i < OX_PERF_CPUS; i++) {
		if (ox_events[i])
			perf_event_disable(ox_events[i]);
	}
}

static DECLARE_WORK(ox_quiet_work, ox_quiet_fn);

/*
 * fd 已交付、共享页已激活后调用：把断点停掉。
 * 在 workqueue 里 disable，避免在 overflow 上下文操作自身 event。
 */
void ox_perf_quiet(void)
{
	if (atomic_cmpxchg(&ox_quiet, 0, 1))
		return;
	schedule_work(&ox_quiet_work);
}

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

/*
 * 断点回调。
 *
 * 必须在这里直接建 fd：get_unused_fd_flags() 操作的是 current->files，
 * 而断点命中时 current 正是发起 ioctl 的用户进程。若挪到 workqueue，
 * current 变成 kworker，fd 会装进 kworker 的 fd 表 -> 用户拿不到且泄漏。
 * perf_event_disable() 也不在这里调，避免在 overflow 上下文禁用自身引入死锁。
 */
void ox_perf_handler(struct perf_event *event, struct perf_sample_data *data,
		     struct pt_regs *regs)
{
	OX_FD_REQ req;
	void __user *uptr;
	int fd;

	if (atomic_read(&ox_fd_done))
		return;

	if (regs->regs[2] != OX_FD_MAGIC)
		return;

	uptr = (void __user *)regs->regs[3];
	if (!OX_ACCESS_OK(VERIFY_WRITE, uptr, sizeof(req)))
		return;

	if (atomic_cmpxchg(&ox_fd_done, 0, 1))
		return;

	memset(&req, 0, sizeof(req));
	req.fd = -1;

	fd = ox_make_fd();
	if (fd < 0) {
		atomic_set(&ox_fd_done, 0);
		return;
	}

	ox_fd = fd;
	req.fd = fd;

	if (copy_to_user(uptr, &req, sizeof(req))) {
		ox_fd = -1;
		return;
	}

	ox_msg = 1;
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

		/* perf_event_enable 返回 void（4.x ~ 6.x 一致） */
		perf_event_enable(ev);

		ox_events[i] = ev;
		ok++;
		msleep(20);
	}

	pr_info("ox: perf armed on %d cpu(s), addr=%px\n", ok,
		(void *)ox_do_vfs_ioctl);
	return ok ? 0 : -ENODEV;
}

void ox_perf_remove(void)
{
	int i;

	cancel_work_sync(&ox_quiet_work);

	for (i = 0; i < OX_PERF_CPUS; i++) {
		if (!ox_events[i])
			continue;
		perf_event_disable(ox_events[i]);
		perf_event_release_kernel(ox_events[i]);
		ox_events[i] = NULL;
	}
}

#else /* OX_USE_KPROBE */

/* 5.10+ 走 kprobe 方案，本文件留空，避免引用 perf_event_* */
int ox_perf_unused;

#endif /* !OX_USE_KPROBE */
