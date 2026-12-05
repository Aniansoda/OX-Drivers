/* sharemem.c —— 共享页分配、mmap 与激活 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/page-flags.h>
#include <linux/vmalloc.h>
#include <asm/memory.h>

#include "comm.h"
#include "compat.h"
#include "sharemem.h"
#include "process.h"
#include "perf.h"
#include "kprobe.h"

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

	/*
	 * 只清 PageReserved，不 kfree：
	 * 用户可能仍持有 mmap 映射，kfree 会让该物理页被复用，
	 * 用户再读写就是野指针 -> 随机 panic。宁可泄漏 4KB。
	 */
	OX_CLEAR_RESERVED(virt_to_page(ox_shared));
	ox_shared = NULL;
}

/*
 * 取共享页的 pfn。
 * kmalloc 在线性映射区 -> __pa()；万一走了 vmalloc -> vmalloc_to_pfn()。
 * 原驱动用 kimage_voffset 手算，对线性映射地址会算错，导致 mmap 到野页。
 */
static int ox_shared_pfn(unsigned long *pfn)
{
	unsigned long p = (unsigned long)ox_shared;

	*pfn = 0;
	if (!p)
		return -EINVAL;

	if (is_vmalloc_addr((void *)p)) {
		*pfn = vmalloc_to_pfn((void *)p);
		return *pfn ? 0 : -EFAULT;
	}

	if (!virt_addr_valid((void *)p))
		return -EFAULT;

	*pfn = __pa((void *)p) >> PAGE_SHIFT;
	return pfn_valid(*pfn) ? 0 : -EFAULT;
}

int ox_shared_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long pfn;
	unsigned long vsize;
	int ret;

	if (!ox_shared)
		return -EINVAL;

	if (ox_shared_pfn(&pfn)) {
		pr_err("ox: shared pfn invalid, ware=%px\n", ox_shared);
		return -EFAULT;
	}

	pr_info("ox: mmap ware=%px pfn=%lu\n", ox_shared, pfn);

	vsize = vma->vm_end - vma->vm_start;
	if (vsize > OX_SHARED_SIZE)
		return -EINVAL;

	ret = remap_pfn_range(vma, vma->vm_start, pfn, vsize,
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

	/* 激活完成，探针不再需要，停掉以减少系统开销 */
#if OX_USE_KPROBE
	ox_kprobe_quiet();
#else
	ox_perf_quiet();
#endif

	return 0;
}
