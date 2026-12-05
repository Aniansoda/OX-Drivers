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

#include "comm.h"
#include "compat.h"
#include "kprobe.h"
#include "sym.h"

static struct kprobe ox_kp;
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
static void ox_give_fd(struct pt_regs *regs, unsigned long uptr)
{
	OX_FD_REQ req;
	int fd;

	if (atomic_read(&ox_fd_done))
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

	if (copy_to_user((void __user *)uptr, &req, sizeof(req))) {
		ox_fd = -1;
		return;
	}

	ox_msg = 1;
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

	ur = (struct pt_regs *)regs->regs[0];
	if (!ur)
		return 0;

	/* arm64 系统调用号在 x8，不依赖 pt_regs->syscallno 字段名 */
	if (ur->regs[8] != 29)	/* __NR_ioctl */
		return 0;

	if (ur->regs[2] != OX_FD_MAGIC)
		return 0;

	ox_give_fd(regs, ur->regs[3]);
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

	ox_give_fd(regs, regs->regs[3]);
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
			pr_info("ox: kprobe on %s ok\n", ox_kp_sym);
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
