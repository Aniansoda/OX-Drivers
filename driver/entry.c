/* entry.c —— 模块入口、全局变量与 file_operations */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/miscdevice.h>
#include <asm/memory.h>

#include "comm.h"
#include "compat.h"
#include "sym.h"
#include "memory.h"
#include "process.h"
#include "touch.h"
#include "perf.h"
#include "kprobe.h"
#include "sharemem.h"
#include "hide.h"
#include "ioctl.h"
#include "uring.h"

/*
 * 排查开关：默认 1。
 * ox_arm=0 时只做 init（符号解析 + 共享页 + 隐藏），不安装 kprobe/perf 探针，
 * 用于确认「卡死是否由探针引起」。
 */
/*
 * 通讯通道默认值按内核版本定:
 *   < 5.4  -> 原版 OX 方案 (perf 断点 / kprobe + anon_inode_getfd 下发 fd)
 *   >= 5.4 -> io_uring_enter 寄生 (kretprobe 夹带, 无 fd)
 * 两侧都可以用参数强制覆盖。
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 4, 0)
#define OX_ARM_DEFAULT   0
#define OX_PARAS_DEFAULT 1
#else
#define OX_ARM_DEFAULT   1
#define OX_PARAS_DEFAULT 0
#endif

static int ox_arm = OX_ARM_DEFAULT;
module_param(ox_arm, int, 0644);
MODULE_PARM_DESC(ox_arm, "1=原版探针下发 fd (<5.7 默认 1)");

static int ox_paras = OX_PARAS_DEFAULT;
module_param(ox_paras, int, 0644);
MODULE_PARM_DESC(ox_paras, "1=io_uring 寄生 (>=5.7 默认 1)");

static int ox_safe = 0;
module_param(ox_safe, int, 0644);
MODULE_PARM_DESC(ox_safe, "1=只做最小初始化(排查模块本身能否安全加载)");

static int ox_no_sym = 0;
module_param(ox_no_sym, int, 0644);
MODULE_PARM_DESC(ox_no_sym, "1=跳过符号解析(排查用, 功能不可用)");

static int ox_misc_on = 0;
module_param(ox_misc_on, int, 0644);
MODULE_PARM_DESC(ox_misc_on, "1=额外注册 misc 设备, 0=只做 /dev/null 寄生(默认)");

static char *ox_dev_name = "ox";
module_param(ox_dev_name, charp, 0644);
MODULE_PARM_DESC(ox_dev_name, "misc 设备名，默认 ox -> /dev/ox");

static struct miscdevice ox_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ox",
	.fops = &ox_fops,
	.mode = 0600,
};

int ox_vertical;
int ox_msg;

struct mm_struct *ox_mm;
u8 *ox_shared;
struct input_dev *ox_touch_dev;

struct mutex ox_touch_lock;
struct mutex ox_coord_lock;

int ox_touch_x;
int ox_touch_y;
u8 ox_touch_down;
int ox_touch_slot;

char ox_name_buf[50];
char ox_tc[44];
char ox_cm[40];
char ox_mb[24];

int ox_fd = -1;

const struct file_operations ox_fops = {
	.owner = THIS_MODULE,
	.read = ox_shared_read,
	.unlocked_ioctl = ox_ioctl,
	.compat_ioctl = ox_compat_ioctl,
	.mmap = ox_shared_mmap,
};

static int __init ox_init(void)
{
	int ret;

	mutex_init(&ox_touch_lock);
	mutex_init(&ox_coord_lock);

	/* KERN_EMERG: 保证不被 loglevel 过滤, 卡死前一定能在 dmesg 看到 */
	printk(KERN_EMERG "ox: init start, safe=%d arm=%d\n", ox_safe, ox_arm);

	if (ox_safe) {
		printk(KERN_EMERG "ox: safe mode, skip everything\n");
		return 0;
	}

	if (ox_dev_name && *ox_dev_name)
		ox_misc.name = ox_dev_name;

	if (ox_misc_on) {
		ret = misc_register(&ox_misc);
		if (ret) {
			pr_err("ox: misc_register failed %d\n", ret);
			return ret;
		}
		pr_info("ox: misc device /dev/%s registered\n", ox_misc.name);
	}

	/* 必须先解析符号: ox_filp_open 等函数指针都在 sym_init 里填 */
	if (!ox_no_sym) {
		ret = ox_sym_init();
		if (ret) {
			pr_err("ox: sym_init failed %d\n", ret);
			return ret;
		}
	}
	printk(KERN_EMERG "ox: sym ok, do_vfs=%px input_list=%px filp_open=%px\n",
		(void *)ox_do_vfs_ioctl, (void *)ox_input_dev_list,
		(void *)ox_filp_open);



	printk(KERN_EMERG "ox: before uring\n");
	if (ox_paras) {
		ret = ox_uring_init();
		if (ret) {
			pr_warn("ox: uring unavailable (%d)\n", ret);
			/* 内核没开 CONFIG_IO_URING 时自动回退到原版探针 */
			if (!ox_arm && OX_ARM_DEFAULT == 0)
				ox_arm = 1;
		}
	}
	if (ox_arm) {
#if OX_USE_KPROBE
		ret = ox_kprobe_install();
		if (ret)
			pr_warn("ox: kprobe install failed (%d)\n", ret);
		else
			pr_info("ox: kprobe armed\n");
#else
		ret = ox_perf_install();
		if (ret)
			pr_warn("ox: perf breakpoint install failed (%d)\n", ret);
		else
			pr_info("ox: perf breakpoint armed\n");
#endif
	} else {
		pr_info("ox: arm=0, skip probe install\n");
	}

	printk(KERN_EMERG "ox: before shared_alloc\n");
	ret = ox_shared_alloc();
	if (ret)
	{
#if OX_USE_KPROBE
		ox_kprobe_remove();
#else
		ox_perf_remove();
#endif
		return ret;
	}

	printk(KERN_EMERG "ox: shared page ok, pfn=%lu\n",
		(unsigned long)__pa(ox_shared) >> PAGE_SHIFT);

	printk(KERN_EMERG "ox: before hide\n");
	ox_hide_module();
	printk(KERN_EMERG "ox: init done\n");

	return 0;
}

static void __exit ox_exit(void)
{
#if OX_USE_KPROBE
	ox_kprobe_remove();
#else
	ox_perf_remove();
#endif
	ox_uring_exit();
	if (ox_misc_on)
		misc_deregister(&ox_misc);
	ox_unbind_pid();
	ox_shared_free();
}

module_init(ox_init);
module_exit(ox_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("XiYue");
MODULE_DESCRIPTION("XiYue");
MODULE_VERSION("1.0");
