/* devhook.c —— /dev/null i_fop 寄生（4.9 ~ 6.18 通用） */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/namei.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/mm.h>

#include "comm.h"
#include "compat.h"
#include "devhook.h"
#include "ioctl.h"
#include "sharemem.h"
#include "sym.h"

/*
 * 跨小版本加载时, struct file / struct inode 的字段偏移由编译期头文件决定。
 * 一旦与运行时内核布局不符, 读 f_inode / f_op 会拿到垃圾指针, 随后
 * inode->i_fop 的解引用直接 oops。这里先做地址合法性判断, 宁可放弃寄生
 * 也不要写坏内存。
 */
static bool ox_kptr(const void *p)
{
	return (unsigned long)p >= 0xffff000000000000UL;
}

static struct file_operations ox_null_fops;
static const struct file_operations *ox_inode_fop_orig;
static struct inode *ox_null_inode;

static long (*ox_real_ioctl)(struct file *, unsigned int, unsigned long);
static int (*ox_real_mmap)(struct file *, struct vm_area_struct *);

static bool ox_is_our_cmd(unsigned int cmd)
{
	switch (cmd) {
	case OX_OP_READ_MEM:
	case OX_OP_WRITE_MEM:
	case OX_OP_MODULE_BASE:
	case OX_OP_TOUCH_UNBIND:
	case OX_OP_TOUCH_BIND:
	case OX_OP_TOUCH_INJECT:
	case OX_OP_RELEASE:
		return true;
	default:
		return false;
	}
}

static long ox_hooked_ioctl(struct file *file, unsigned int cmd,
			    unsigned long arg)
{
	if (!ox_is_our_cmd(cmd)) {
		if (ox_real_ioctl)
			return ox_real_ioctl(file, cmd, arg);
		return -ENOTTY;	/* null_fops 本来就没有 ioctl */
	}
	return ox_ioctl(file, cmd, arg);
}

static int ox_hooked_mmap(struct file *file, struct vm_area_struct *vma)
{
	if (!vma)
		return -EINVAL;

	if (vma->vm_pgoff == (OX_MMAP_MAGIC_OFFSET >> PAGE_SHIFT))
		return ox_shared_mmap(file, vma);

	if (ox_real_mmap)
		return ox_real_mmap(file, vma);

	return -ENODEV;	/* null_fops 没有 mmap，保持原语义 */
}

int ox_devhook_install(void)
{
	struct file *f;
	struct inode *inode;
	const struct file_operations *real;

	if (!ox_filp_open) {
		pr_err("ox: filp_open unresolved\n");
		return -ENOENT;
	}

	f = ox_filp_open(OX_HOOK_PATH, O_RDONLY, 0);
	if (IS_ERR(f)) {
		pr_err("ox: filp_open %s failed %ld\n", OX_HOOK_PATH, PTR_ERR(f));
		return PTR_ERR(f);
	}

	inode = f->f_inode;
	real = f->f_op;
	if (!ox_kptr(inode) || !ox_kptr(real)) {
		pr_err("ox: inode/fops not kernel pointers (inode=%px fop=%px), layout mismatch\n",
		       inode, real);
		if (ox_filp_close) ox_filp_close(f, NULL);
		return -EIO;
	}

	ox_real_ioctl = real->unlocked_ioctl;
	ox_real_mmap = real->mmap;

	memcpy(&ox_null_fops, real, sizeof(ox_null_fops));

	ox_null_fops.open = NULL;
	ox_null_fops.unlocked_ioctl = ox_hooked_ioctl;
	ox_null_fops.mmap = ox_hooked_mmap;
	ox_null_fops.owner = NULL;

	ox_inode_fop_orig = inode->i_fop;
	ox_null_inode = inode;

	WRITE_ONCE(inode->i_fop, &ox_null_fops);

	if (ox_filp_close) ox_filp_close(f, NULL);

	pr_info("ox: i_fop hooked inode=%px orig=%px new=%px\n",
		ox_null_inode, ox_inode_fop_orig, &ox_null_fops);
	return 0;
}

void ox_devhook_remove(void)
{
	if (!ox_null_inode || !ox_inode_fop_orig)
		return;

	WRITE_ONCE(ox_null_inode->i_fop, ox_inode_fop_orig);
	ox_null_inode = NULL;
	ox_inode_fop_orig = NULL;

	pr_info("ox: i_fop restored\n");
}