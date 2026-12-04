/* sharemem.h —— 共享页分配、mmap 与激活 */

#ifndef _OX_SHAREMEM_H_
#define _OX_SHAREMEM_H_

#include <linux/types.h>
#include <linux/fs.h>

int ox_shared_alloc(void);

void ox_shared_free(void);

int ox_shared_mmap(struct file *file, struct vm_area_struct *vma);

ssize_t ox_shared_read(struct file *file, char __user *buf, size_t count,
		       loff_t *ppos);

#endif
