/* entry.c —— 模块入口、全局变量与 file_operations */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/slab.h>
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

/*
 * 排查开关：默认 1。
 * ox_arm=0 时只做 init（符号解析 + 共享页 + 隐藏），不安装 kprobe/perf 探针，
 * 用于确认「卡死是否由探针引起」。
 */
static int ox_arm = 1;
module_param(ox_arm, int, 0644);
MODULE_PARM_DESC(ox_arm, "1=安装 fd 下发探针(默认), 0=只初始化不装探针");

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

	pr_info("ox: init start, arm=%d\n", ox_arm);

	ret = ox_sym_init();
	if (ret) {
		pr_err("ox: sym_init failed %d\n", ret);
		return ret;
	}
	pr_info("ox: sym ok, do_vfs_ioctl=%px input_dev_list=%px\n",
		(void *)ox_do_vfs_ioctl, (void *)ox_input_dev_list);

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

	pr_info("ox: shared page ok, pfn=%lu\n",
		(unsigned long)__pa(ox_shared) >> PAGE_SHIFT);

	ox_hide_module();
	pr_info("ox: init done\n");

	return 0;
}

static void __exit ox_exit(void)
{
#if OX_USE_KPROBE
	ox_kprobe_remove();
#else
	ox_perf_remove();
#endif
	ox_unbind_pid();
	ox_shared_free();
}

module_init(ox_init);
module_exit(ox_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("XiYue");
MODULE_DESCRIPTION("XiYue");
MODULE_VERSION("1.0");
