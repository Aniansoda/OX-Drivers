/* sym.c —— 内核符号解析 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/kallsyms.h>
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

unsigned long ox_kaddr_lookup_name(const char *name)
{
	char *buf;
	char *needle;
	unsigned long start;
	unsigned long found = 0;
	size_t needle_len;
	int i;

	if (!name || !*name)
		return 0;

	buf = kmalloc(0xff, GFP_KERNEL);
	if (!buf)
		return 0;

	needle = kmalloc(strlen(name) + 5, GFP_KERNEL);
	if (!needle)
	{
		kfree(buf);
		return 0;
	}

	strcpy(needle, name);
	strcat(needle, "+0x0");
	needle_len = strlen(needle);

	start = (unsigned long)sprint_symbol & 0xffffffffff000000UL;

	for (i = 0; i < 0x400000; i++, start += 4)
	{
		sprint_symbol(buf, start);
		if (!strncmp(buf, needle, needle_len))
		{
			found = start;
			break;
		}
	}

	kfree(needle);
	kfree(buf);
	return found;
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
