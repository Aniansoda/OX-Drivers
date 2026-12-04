/* sharemem.c —— 共享页分配、mmap 与激活 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/page-flags.h>

#include "comm.h"
#include "compat.h"
#include "sharemem.h"
#include "process.h"

static const char ox_vrfy[2] = "1";

int ox_shared_alloc(void)
{
	unsigned long page;

	page = (unsigned long)kmalloc(OX_SHARED_SIZE, GFP_KERNEL);
	if (!page)
		return -ENOMEM;

	ox_shared = (u8 *)page;
	SetPageReserved(virt_to_page((void *)page));

	return 0;
}

void ox_shared_free(void)
{
	if (!ox_shared)
		return;

	OX_CLEAR_RESERVED(virt_to_page(ox_shared));
	kfree(ox_shared);
	ox_shared = NULL;
}

int ox_shared_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long phys;
	unsigned long vsize;
	int ret;

	if (!ox_shared)
		return -EINVAL;

	if ((unsigned long)ox_shared & (1UL << 38))
		phys = (unsigned long)ox_shared - OX_KIMAGE_VOFFSET;
	else
		phys = ((unsigned long)ox_shared & 0x3fffffffffUL) + OX_MEMSTART;

	vsize = vma->vm_end - vma->vm_start;
	ret = remap_pfn_range(vma, vma->vm_start, phys >> PAGE_SHIFT, vsize,
			      vma->vm_page_prot);

	return ret ? -EAGAIN : 0;
}

ssize_t ox_shared_read(struct file *file, char __user *buf, size_t count,
		       loff_t *ppos)
{
	pid_t pid;

	if (!ox_shared)
		return -EINVAL;

	if (ox_shared[OX_OFF_FLAG])
		return 0;

	if (strcmp(ox_vrfy, (char *)ox_shared + OX_OFF_VRFY))
	{
		ox_shared[OX_OFF_STATE] = OX_STATE_FAIL;
		return 0;
	}

	pid = *(pid_t *)(ox_shared + OX_OFF_PID);
	if (!ox_bind_pid(pid))
	{
		ox_shared[OX_OFF_STATE] = OX_STATE_FAIL;
		return 0;
	}

	ox_vertical = 1;
	ox_shared[OX_OFF_STATE] = OX_STATE_OK;

	return 0;
}
