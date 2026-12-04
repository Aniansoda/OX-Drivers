/* compat.h —— 4.9 ~ 6.18 内核版本兼容层 */

#ifndef _OX_COMPAT_H_
#define _OX_COMPAT_H_

#include <linux/version.h>
#include <linux/mm.h>
#include <linux/types.h>

extern phys_addr_t *ox_memstart_addr;
extern u64 *ox_kimage_voffset;

#define OX_MEMSTART (ox_memstart_addr ? *ox_memstart_addr : 0)
#define OX_KIMAGE_VOFFSET (ox_kimage_voffset ? *ox_kimage_voffset : 0)

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
#define OX_PAGE_OFFSET      0xffffff8000000000UL
#define OX_PTE_ADDR_MASK    0x7ffffff000UL
#else
#define OX_PAGE_OFFSET      0xffffffc000000000UL
#define OX_PTE_ADDR_MASK    0x3ffffff000UL
#endif

#if defined(CONFIG_ARM64_PA_BITS_52) || \
	(defined(CONFIG_ARM64_PA_BITS) && CONFIG_ARM64_PA_BITS == 52)
#define OX_PA_BITS_52 1
#else
#define OX_PA_BITS_52 0
#endif

#define OX_PTE_VALID_BIT    (1UL << 10)

#define OX_PGD_INDEX(va)    (((va) >> 30) & 0x1ffUL)
#define OX_PMD_INDEX(va)    (((va) >> 21) & 0x1ffUL)
#define OX_PTE_INDEX(va)    (((va) >> 12) & 0x1ffUL)

#ifndef OX_TOUCH_LAYOUT
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
#define OX_TOUCH_LAYOUT 1
#else
#define OX_TOUCH_LAYOUT 0
#endif
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 11, 0)
#define OX_CLEAR_RESERVED(page) ClearPageReserved(page)
#else
#define OX_CLEAR_RESERVED(page) clear_bit(PG_reserved, &(page)->flags)
#endif

#define OX_ANON_FD(name, fops, priv, flags) \
	anon_inode_getfd(name, fops, priv, flags)

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 0, 0)
#define OX_ACCESS_OK(type, addr, size) access_ok(addr, size)
#else
#define OX_ACCESS_OK(type, addr, size) access_ok(type, addr, size)
#endif

#if defined(CONFIG_HARDENED_USERCOPY)
#define OX_CHECK_OBJECT_SIZE(ptr, n, to_user) \
	__check_object_size(ptr, n, to_user)
#else
#define OX_CHECK_OBJECT_SIZE(ptr, n, to_user) do { } while (0)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0)
#define OX_HAVE_VMA_ITER 1
#else
#define OX_HAVE_VMA_ITER 0
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
#include <linux/mmap_lock.h>
#define ox_mmap_read_lock(mm)   mmap_read_lock(mm)
#define ox_mmap_read_unlock(mm) mmap_read_unlock(mm)
#else
#define ox_mmap_read_lock(mm)   down_read(&(mm)->mmap_sem)
#define ox_mmap_read_unlock(mm) up_read(&(mm)->mmap_sem)
#endif

/* 4.9 起就是 5 参数（含 context），全版本统一 */
#define OX_PERF_CREATE(attr, cpu, task, handler) \
	perf_event_create_kernel_counter(attr, cpu, task, handler, NULL)

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
#define OX_USE_ANON_GETFILE 1
#else
#define OX_USE_ANON_GETFILE 0
#endif

/* fd 下发机制：4.x/5.4 用 perf 硬件断点，5.10+ 用 kprobe
 *   4.9 / 4.14 / 4.19 / 5.4   perf HW_BREAKPOINT_X  on do_vfs_ioctl
 *   5.10                      kprobe               on do_vfs_ioctl
 *   5.15 / 6.1 / 6.6          kprobe               on el0_svc_common
 * do_vfs_ioctl 在 5.11 被删除，5.15+ 必须换 el0_svc_common。
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
#define OX_USE_KPROBE 1
#else
#define OX_USE_KPROBE 0
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 15, 0)
#define OX_KPROBE_EL0 1
#else
#define OX_KPROBE_EL0 0
#endif

#if OX_KPROBE_EL0
#define OX_KPROBE_TARGET_1 "el0_svc_common"
#define OX_KPROBE_TARGET_2 "el0_svc"
#define OX_KPROBE_TARGET_3 "invoke_syscall"
#else
#define OX_KPROBE_TARGET_1 "do_vfs_ioctl"
#define OX_KPROBE_TARGET_2 "ksys_ioctl"
#define OX_KPROBE_TARGET_3 "__arm64_sys_ioctl"
#endif

#endif /* _OX_COMPAT_H_ */
