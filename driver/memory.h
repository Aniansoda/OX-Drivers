/* memory.h —— 页表遍历与内存读写 */

#ifndef _OX_MEMORY_H_
#define _OX_MEMORY_H_

#include <linux/types.h>
#include <linux/mm.h>

u64 ox_translate(struct mm_struct *mm, u64 va);

int ox_read_phys(u64 pa, void *buf, size_t size);
int ox_write_phys(u64 pa, const void *buf, size_t size);

int ox_read_mem(u64 va, void *buf, size_t size);
int ox_write_mem(u64 va, const void *buf, size_t size);

#endif
