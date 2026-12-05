/*
 * uring.c —— io_uring_enter 寄生通道
 *
 * 复刻 Wind-drivers (paras=uring) 的做法:
 * 用 kretprobe 挂在 __arm64_sys_io_uring_enter 上, 在 syscall 返回处
 * 读一次用户传进来的 argp 缓冲。用户只要把载荷放进 argp 正常调一次
 * io_uring_enter, 驱动就能拿到命令。
 *
 * 好处: 不建 socket、不注册设备节点、不产生额外 syscall、不改任何全局
 * 结构(不像 /dev/null 的 i_fop 那样影响全系统)。
 *
 * 前提: 内核开了 CONFIG_IO_URING 且未被 kernel.io_uring_disabled 禁用,
 * 否则 __arm64_sys_io_uring_enter 不存在, 注册探针返回 -ENOENT。
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kprobes.h>
#include <linux/ptrace.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/percpu.h>
#include <linux/version.h>

#include "comm.h"
#include "compat.h"
#include "ioctl.h"
#include "uring.h"

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 4, 0)

/* ---------------- 载荷格式 (与用户态 ox_driver_user.h 保持一致) ---------------- */
struct ox_uring_hdr {
	u8  m[4];
	u32 seq;
	u32 op;
	u64 arg;
	u32 sum;
} __packed;

#define OX_URING_HDR_LEN 24

#define OM0 0x4Fu	/* 'O' */
#define OM1 0x58u	/* 'X' */
#define OM2 0x4Eu	/* 'N' */
#define OM3 0x54u	/* 'T' */

static inline bool ox_uring_magic_ok(const struct ox_uring_hdr *h)
{
	return h->m[0] == OM0 && h->m[1] == OM1 &&
	       h->m[2] == OM2 && h->m[3] == OM3;
}

static inline u32 ox_uring_sum(const struct ox_uring_hdr *h)
{
	return (u32)h->seq * 0x9E3779B1u ^ (u32)h->op ^
	       (u32)(h->arg >> 32) ^ (u32)h->arg;
}

static DEFINE_PER_CPU(int, ox_uring_depth);
static u64 ox_uring_reqs;

/*
 * 解析载荷并分发。
 * op 就是 OX 原有的 ioctl 命令字, arg 是用户态参数结构体地址,
 * 内部继续走 ox_ioctl() 的 copy_from_user 逻辑, 不需要共享页。
 */
static noinline int ox_uring_try(void __user *buf, unsigned long len)
{
	struct ox_uring_hdr h, r;
	long ret;
	int *depth;

	if (!buf || len < OX_URING_HDR_LEN)
		return 0;

	/* 递归保护: ox_ioctl 内部可能再次触发 syscall */
	depth = this_cpu_ptr(&ox_uring_depth);
	if (*depth)
		return 0;

	if (copy_from_user(&h, buf, sizeof(h)))
		return 0;

	if (!ox_uring_magic_ok(&h) || h.sum != ox_uring_sum(&h))
		return 0;

	/* 寄生通道本身就是授权凭证, 不需要共享页激活 */
	ox_vertical = 1;

	(*depth)++;
	ret = ox_ioctl(NULL, h.op, (unsigned long)h.arg);
	(*depth)--;

	ox_uring_reqs++;

	/* 结果回写: 复用 arg 字段, 客户端按 seq 匹配 */
	r = h;
	r.arg = (u64)ret;
	r.sum = ox_uring_sum(&r);
	(void)copy_to_user(buf, &r, sizeof(r));
	return 1;
}

/* arm64 syscall wrapper: regs->regs[0] 是用户态 pt_regs 指针 */
static struct pt_regs *ox_uring_uregs(struct pt_regs *regs)
{
	struct pt_regs *ur = (struct pt_regs *)regs->regs[0];

	if (!ur || !user_mode(ur))
		return NULL;
	return ur;
}

static int ox_uring_entry(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	struct pt_regs *ur = ox_uring_uregs(regs);
	u64 *save = (u64 *)ri->data;

	if (!ur)
		return 0;

	/* io_uring_enter(fd, to_submit, min_complete, flags, argp, argsz)
	 * arm64 wrapper 的 x4 = argp, x5 = argsz */
	save[0] = ur->regs[4];
	save[1] = ur->regs[5];
	return 0;
}

static int ox_uring_ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	u64 *save = (u64 *)ri->data;

	/* 不关心 enter 是否成功: 只要 argp 可读就能取载荷 */
	(void)regs_return_value(regs);
	if (!save[0] || save[1] < OX_URING_HDR_LEN)
		return 0;

	(void)ox_uring_try((void __user *)save[0], (unsigned long)save[1]);
	return 0;
}

static struct kretprobe ox_uring_krp = {
	.kp.symbol_name = "__arm64_sys_io_uring_enter",
	.entry_handler = ox_uring_entry,
	.handler = ox_uring_ret,
	.data_size = 2 * sizeof(u64),
	.maxactive = 32,
};

static int ox_uring_registered;

int ox_uring_init(void)
{
	int ret;

	ret = register_kretprobe(&ox_uring_krp);
	if (ret) {
		pr_err("ox: uring probe on %s failed %d (CONFIG_IO_URING off?)\n",
		       ox_uring_krp.kp.symbol_name, ret);
		return ret;
	}

	ox_uring_registered = 1;
	pr_info("ox: uring paras ready\n");
	return 0;
}

void ox_uring_exit(void)
{
	if (!ox_uring_registered)
		return;

	unregister_kretprobe(&ox_uring_krp);
	ox_uring_registered = 0;
	pr_info("ox: uring paras off, %llu reqs\n",
		(unsigned long long)ox_uring_reqs);
}

#else /* < 5.4: 内核没有 io_uring, 留空桩保证入口可链接 */

int ox_uring_init(void)
{
	return -ENOSYS;
}

void ox_uring_exit(void)
{
}

#endif
