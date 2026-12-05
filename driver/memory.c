/* memory.c —— 页表遍历与内存读写 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/io.h>
#include <linux/uaccess.h>
#include <linux/sched.h>

#include "comm.h"
#include "compat.h"
#include "memory.h"
#include <asm/pgtable.h>

u64 ox_translate(struct mm_struct *mm, u64 va)
{
	u64 *tbl;
	u64 pud, pmd, pte;

	if (!mm || !mm->pgd)
		return 0;

	tbl = (u64 *)mm->pgd;
	pud = tbl[OX_PGD_INDEX(va)];
	/* arm64 表描述符: bit0=valid, bit1=table/block，必须是 table(0x3) */
	if ((pud & 0x3) != 0x3)
		return 0;

	tbl = (u64 *)(((pud & OX_PTE_ADDR_MASK) - OX_MEMSTART)
		      | OX_PAGE_OFFSET);
	pmd = tbl[OX_PMD_INDEX(va)];
	if (!pmd)
		return 0;

	/* 大页（block 描述符）不支持，直接拒绝，避免当页表解引用 */
	if ((pmd & 0x3) != 0x3)
		return 0;

	tbl = (u64 *)(((pmd & OX_PTE_ADDR_MASK) - OX_MEMSTART)
		      | OX_PAGE_OFFSET);
	pte = tbl[OX_PTE_INDEX(va)];
	if (!(pte & OX_PTE_VALID_BIT))
		return 0;

#if OX_PA_BITS_52

	return ((pte & OX_PTE_ADDR_MASK) | ((pte & 0x300UL) << 42))
	       | (va & 0xfff);
#else
	return (pte & OX_PTE_ADDR_MASK) | (va & 0xfff);
#endif
}

int ox_read_phys(u64 pa, void *buf, size_t size)
{
	void *mapped;
	int ok;

	if (!size || size > 0x1000)
		return 0;
	if ((pa & 0xfff) + size > 0x1000)
		return 0;
	if (!pfn_valid(pa >> PAGE_SHIFT))
		return 0;

	mapped = ioremap_cache(pa, size);
	if (!mapped)
		return 0;

	OX_CHECK_OBJECT_SIZE(mapped, size, true);
	ok = (copy_to_user((void __user *)buf, mapped, size) == 0);
	iounmap(mapped);

	return ok;
}

int ox_write_phys(u64 pa, const void *buf, size_t size)
{
	void *mapped;
	size_t left;
	int ok;

	if (!size || size > 0x1000)
		return 0;
	if ((pa & 0xfff) + size > 0x1000)
		return 0;
	if (!pfn_valid(pa >> PAGE_SHIFT))
		return 0;

	mapped = ioremap_cache(pa, size);
	if (!mapped)
		return 0;

	OX_CHECK_OBJECT_SIZE(mapped, size, false);
	left = copy_from_user(mapped, (const void __user *)buf, size);
	ok = (left == 0);
	if (left)
		memset(mapped + (size - left), 0, left);
	iounmap(mapped);

	return ok;
}

int ox_read_mem(u64 va, void *buf, size_t size)
{
	u64 pa;

	if (!ox_mm)
		return 0;

	pa = ox_translate(ox_mm, va);
	if (!pa)
		return 0;

	return ox_read_phys(pa, buf, size);
}

int ox_write_mem(u64 va, const void *buf, size_t size)
{
	u64 pa;

	if (!ox_mm)
		return 0;

	pa = ox_translate(ox_mm, va);
	if (!pa)
		return 0;

	return ox_write_phys(pa, buf, size);
}
