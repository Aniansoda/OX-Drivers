/* process.c —— 目标进程绑定与模块基址 */

#include <linux/version.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/sched.h>
/* linux/sched/mm.h 是 4.11 才拆出来的，4.9 没有 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 11, 0)
#include <linux/sched/mm.h>
#else
/* 4.9 / 4.10 没有 sched/mm.h，这两个原型在 sched.h 里；重复声明仅作保险 */
extern struct mm_struct *get_task_mm(struct task_struct *task);
extern void mmput(struct mm_struct *);
#endif
#include <linux/pid.h>
#include <linux/mm.h>
#include <linux/fs.h>
#include <linux/string.h>
#include <linux/namei.h>
#include <linux/err.h>

#include "comm.h"
#include "compat.h"
#include "process.h"
#include "sym.h"

#if OX_HAVE_VMA_ITER
#include <linux/mm_types.h>
#include <linux/maple_tree.h>
#endif

#define OX_PATH_MAX 256

int ox_bind_pid(pid_t pid)
{
	struct pid *p;
	struct task_struct *task;
	struct mm_struct *mm;

	p = find_get_pid(pid);
	if (!p)
		return 0;

	task = get_pid_task(p, PIDTYPE_PID);
	if (!task)
		return 0;

	mm = get_task_mm(task);
	if (!mm)
		return 0;

	/*
	 * 必须持有这个引用直到解绑：
	 * get_task_mm() 返回的是带引用的 mm，若这里 mmput() 后再保存指针，
	 * 目标进程退出后 mm 被释放，ox_mm 变成悬空指针，
	 * 后续 translate() 解引用已释放内存 -> 随机 panic。
	 */
	if (ox_mm && ox_mm != mm)
		mmput(ox_mm);

	ox_mm = mm;
	return 1;
}

void ox_unbind_pid(void)
{
	if (ox_mm) {
		mmput(ox_mm);
		ox_mm = NULL;
	}
}

static char *ox_vma_path(struct vm_area_struct *vma, char *buf, int buflen)
{
	struct dentry *dentry;

	if (!vma->vm_file)
		return NULL;

	if (ox_file_path)
	{
		char *p = ox_file_path(vma->vm_file, buf, buflen);
		if (!IS_ERR_OR_NULL(p))
			return p;
	}

	dentry = vma->vm_file->f_path.dentry;
	if (!dentry || !dentry->d_name.name)
		return NULL;

	strncpy(buf, dentry->d_name.name, buflen - 1);
	buf[buflen - 1] = '\0';
	return buf;
}

unsigned long ox_module_base(pid_t pid, const char *module_name)
{
	struct pid *p;
	struct task_struct *task;
	struct mm_struct *mm;
	struct vm_area_struct *vma;
	char path[OX_PATH_MAX];
	char *base;
	unsigned long ret = (unsigned long)-1;
#if OX_HAVE_VMA_ITER
	struct vma_iterator vmi;
#endif

	if (!module_name || !*module_name)
		return ret;

	p = find_get_pid(pid);
	if (!p)
		return ret;

	task = get_pid_task(p, PIDTYPE_PID);
	if (!task)
		return ret;

	mm = get_task_mm(task);
	if (!mm)
		return ret;

	ox_mmap_read_lock(mm);

#if OX_HAVE_VMA_ITER
	vma_iter_init(&vmi, mm, 0);
	for_each_vma(vmi, vma)
#else
	for (vma = mm->mmap; vma; vma = vma->vm_next)
#endif
	{
		if (!vma->vm_file)
			continue;

		base = ox_vma_path(vma, path, sizeof(path));
		if (!base)
			continue;

		{
			char *slash = strrchr(base, '/');
			if (slash)
				base = slash + 1;
		}

		if (!strcmp(base, module_name))
		{
			ret = vma->vm_start -
			      (unsigned long)(vma->vm_pgoff << PAGE_SHIFT);
			break;
		}
	}

	ox_mmap_read_unlock(mm);
	mmput(mm);

	return ret;
}
