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

/*
 * /dev/null 是全系统共享的同一个 inode，这里挂上去之后
 * 所有进程对 /dev/null 的 ioctl 都会进来。
 * 所以非我方命令必须原样转发，保持原行为。
 */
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
	if (!inode || !real) {
		pr_err("ox: no inode/fops on %s\n", OX_HOOK_PATH);
		if (ox_filp_close) ox_filp_close(f, NULL);
		return -EIO;
	}

	ox_real_ioctl = real->unlocked_ioctl;
	ox_real_mmap = real->mmap;

	/*
	 * 必须整体 memcpy：
	 * 6.12 起 struct file_operations 在 owner 后面新增了 fop_flags，
	 * 逐字段初始化在 4.9 和 6.12 上会各错一次。
	 */
	memcpy(&ox_null_fops, real, sizeof(ox_null_fops));

	ox_null_fops.open = NULL;	/* 避免 open 递归进我们的表 */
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