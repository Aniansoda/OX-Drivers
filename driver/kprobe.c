/* kprobe.c —— kprobe 版 fd 下发（5.10+） */

#include "compat.h"

#if OX_USE_KPROBE

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kprobes.h>
#include <linux/sched.h>
#include <linux/uaccess.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/fdtable.h>
#include <linux/anon_inodes.h>
#include <linux/atomic.h>
#include <linux/string.h>
#include <linux/version.h>
#include <linux/ptrace.h>
#include <linux/interrupt.h>
#include <linux/task_work.h>
#include <linux/sched/task.h>
#include <linux/irqflags.h>

#include "comm.h"
#include "compat.h"
#include "kprobe.h"
#include "sym.h"

static struct kprobe ox_kp;

struct ox_tw {
	struct callback_head cb;
	unsigned long uptr;
};

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0)
#define OX_TWA_MODE TWA_RESUME
#else
#define OX_TWA_MODE true
#endif
static atomic_t ox_fd_done = ATOMIC_INIT(0);
static atomic_t ox_kp_armed = ATOMIC_INIT(0);
static char ox_kp_sym[64];
static int ox_kp_registered;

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
 * 交付 fd。
 * 在 kprobe handler 里调用，current 是发起 syscall 的用户进程，
 * get_unused_fd_flags() 装进的是这个进程的 fd 表。
 */
static void ox_give_fd(unsigned long uptr)
{
	OX_FD_REQ req;
	int fd;

	memset(&req, 0, sizeof(req));
	req.fd = -1;

	fd = ox_make_fd();
	if (fd < 0)
		return;

	ox_fd = fd;
	req.fd = fd;

	if (copy_to_user((void __user *)uptr, &req, sizeof(req))) {
		ox_fd = -1;
		return;
	}

	ox_msg = 1;
}

/*
 * task_work 回调：在目标进程返回用户态时执行，current 就是该进程，
 * 且处于正常可睡眠上下文，anon_inode_getfd / copy_to_user 都安全。
 * 不能在 kprobe 里直接做：那里 preempt_disable，睡眠直接 BUG。
 */
static void ox_tw_fn(struct callback_head *cb)
{
	struct ox_tw *t = container_of(cb, struct ox_tw, cb);

	ox_give_fd(t->uptr);
	kfree(t);
}

static void ox_queue_deliver(unsigned long uptr)
{
	struct ox_tw *t;

	if (atomic_read(&ox_fd_done))
		return;
	if (atomic_cmpxchg(&ox_fd_done, 0, 1))
		return;

	t = kmalloc(sizeof(*t), GFP_ATOMIC);
	if (!t) {
		atomic_set(&ox_fd_done, 0);
		return;
	}

	t->uptr = uptr;
	init_task_work(&t->cb, ox_tw_fn);

	if (task_work_add(current, &t->cb, OX_TWA_MODE)) {
		kfree(t);
		atomic_set(&ox_fd_done, 0);
	}
}

#if OX_KPROBE_EL0
/*
 * 挂 el0_svc_common(struct pt_regs *regs, int scno, int sc_nr, ...)
 *   regs->regs[0] = 指向用户寄存器的 pt_regs 指针
 * 用户寄存器: regs[8] = syscall 号, regs[2] = ioctl arg, regs[3] = 用户指针
 */
static int ox_kp_handler(struct kprobe *p, struct pt_regs *regs)
{
	struct pt_regs *ur;

	if (!atomic_read(&ox_kp_armed))
		return 0;

	/* kprobe 运行在 preempt_disable 的 trap 上下文，睡眠会 BUG */
	if (in_interrupt() || irqs_disabled())
		return 0;

	/*
	 * 原版协议（6.1 handler_pre 反汇编确认）：
	 *   el0_svc_common(regs, scno, ...)  ->  regs[1] = scno
	 *   用户 pt_regs:  regs[1] = ioctl cmd = 0x666
	 *                  regs[2] = 用户缓冲指针
	 */
	if (regs->regs[1] != 29)	/* __NR_ioctl */
		return 0;

	ur = (struct pt_regs *)regs->regs[0];
	if (!ur)
		return 0;

	if (ur->regs[1] != OX_FD_MAGIC)
		return 0;

	ox_queue_deliver(ur->regs[2]);
	return 0;
}
#else
/*
 * 挂 do_vfs_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
 * 用户态需保证 x3 指向缓冲（见 ox_driver_user.h 的 ox_ioctl_x3）。
 */
static int ox_kp_handler(struct kprobe *p, struct pt_regs *regs)
{
	if (!atomic_read(&ox_kp_armed))
		return 0;

	if (regs->regs[2] != OX_FD_MAGIC)
		return 0;

	ox_queue_deliver(regs->regs[3]);
	return 0;
}
#endif

static const char *ox_kp_candidates[] = {
	OX_KPROBE_TARGET_1,
	OX_KPROBE_TARGET_2,
	OX_KPROBE_TARGET_3,
	NULL
};

int ox_kprobe_install(void)
{
	int i;
	int ret = -ENOENT;

	atomic_set(&ox_kp_armed, 1);
	ox_kp.pre_handler = ox_kp_handler;

	for (i = 0; ox_kp_candidates[i]; i++) {
		strncpy(ox_kp_sym, ox_kp_candidates[i], sizeof(ox_kp_sym) - 1);
		ox_kp_sym[sizeof(ox_kp_sym) - 1] = '\0';
		ox_kp.symbol_name = ox_kp_sym;

		ret = register_kprobe(&ox_kp);
		if (!ret) {
			ox_kp_registered = 1;
			pr_info("ox: kprobe on %s addr=%px ok\n",
				ox_kp_sym, ox_kp.addr);
			return 0;
		}
		pr_warn("ox: kprobe on %s failed (%d)\n", ox_kp_sym, ret);
	}

	atomic_set(&ox_kp_armed, 0);
	return ret;
}

void ox_kprobe_quiet(void)
{
	atomic_set(&ox_kp_armed, 0);
}

void ox_kprobe_remove(void)
{
	atomic_set(&ox_kp_armed, 0);
	if (ox_kp_registered) {
		unregister_kprobe(&ox_kp);
		ox_kp_registered = 0;
	}
}

#else /* !OX_USE_KPROBE */

/* 4.x/5.4 走 perf 方案，本文件留空，避免引用 register_kprobe */
int ox_kprobe_unused;

#endif /* OX_USE_KPROBE */
