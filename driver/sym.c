/* sym.c —— 内核符号解析 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/kallsyms.h>
#include <linux/kprobes.h>
#include <linux/fs.h>

#include "sym.h"
#include "compat.h"

unsigned long (*ox_kallsyms_lookup_name)(const char *name);
unsigned long ox_do_vfs_ioctl;
struct list_head *ox_input_dev_list;
char *(*ox_file_path)(struct file *filp, char *buf, int buflen);
struct file *(*ox_filp_open)(const char *filename, int flags, umode_t mode);
int (*ox_filp_close)(struct file *filp, fl_owner_t id);
phys_addr_t *ox_memstart_addr;
u64 *ox_kimage_voffset;

/*
 * 解析 kallsyms_lookup_name 的地址。
 *
 * 不能用"从 sprint_symbol 起逐 4 字节扫描"的老办法: 上限 0x400000 次,
 * 每次都要跑一遍 sprint_symbol(查 kallsyms 表 + 格式化), 跑满就是几十秒,
 * 全程占着 CPU, watchdog 直接判 soft lockup -> panic 重启。
 *
 * 改用临时 kprobe: register_kprobe() 内部靠 kallsyms 查符号名,
 * 一次调用就能拿到地址, 耗时微秒级。
 */
unsigned long ox_kaddr_lookup_name(const char *name)
{
	struct kprobe kp;
	unsigned long addr = 0;

	if (!name || !*name)
		return 0;

	memset(&kp, 0, sizeof(kp));
	kp.symbol_name = name;

	if (register_kprobe(&kp) < 0)
		return 0;

	addr = (unsigned long)kp.addr;
	unregister_kprobe(&kp);
	return addr;
}

int ox_sym_init(void)
{
	unsigned long kln;

	kln = ox_kaddr_lookup_name("kallsyms_lookup_name");
	if (!kln)
	{
		pr_err("ox: kallsyms_lookup_name not found\n");
		return -ENOENT;
	}

	ox_kallsyms_lookup_name = (void *)kln;

	/*
	 * do_vfs_ioctl 在 5.11 被删除。
	 * 只有 perf 方案（4.x/5.4）和 5.10 的 kprobe 方案需要它；
	 * 5.15+ 走 el0_svc_common，不必需。
	 */
#if !OX_USE_KPROBE || !OX_KPROBE_EL0
	ox_do_vfs_ioctl = ox_kallsyms_lookup_name("do_vfs_ioctl");
	if (!ox_do_vfs_ioctl || ox_do_vfs_ioctl == (unsigned long)-1)
	{
		pr_err("ox: do_vfs_ioctl not found\n");
		return -ENOENT;
	}
#else
	ox_do_vfs_ioctl = 0;
#endif

	ox_input_dev_list = (struct list_head *)
		ox_kallsyms_lookup_name("input_dev_list");
	if (!ox_input_dev_list || ox_input_dev_list == (struct list_head *)-1)
	{
		pr_err("\0013Failed to locate input_dev_list.\n");
		return -ENOENT;
	}

	ox_file_path = (void *)ox_kallsyms_lookup_name("file_path");
	if (ox_file_path == (void *)-1)
		ox_file_path = NULL;

	ox_memstart_addr = (phys_addr_t *)ox_kallsyms_lookup_name("memstart_addr");
	if (ox_memstart_addr == (phys_addr_t *)-1)
		ox_memstart_addr = NULL;

	ox_kimage_voffset = (u64 *)ox_kallsyms_lookup_name("kimage_voffset");
	if (ox_kimage_voffset == (u64 *)-1)
		ox_kimage_voffset = NULL;

	return 0;
}
