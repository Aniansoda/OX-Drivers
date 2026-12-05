/* sym.h —— 内核符号解析 */

#ifndef _OX_SYM_H_
#define _OX_SYM_H_

#include <linux/types.h>
#include <linux/list.h>

extern unsigned long (*ox_kallsyms_lookup_name)(const char *name);

extern unsigned long ox_do_vfs_ioctl;

extern struct list_head *ox_input_dev_list;

extern char *(*ox_file_path)(struct file *filp, char *buf, int buflen);

/*
 * filp_open 的运行时地址。
 * AOSP GKI 每代都把它的符号命名空间改名（VFS_internal_... /
 * ANDROID_GKI_VFS_internal_...），硬编码 MODULE_IMPORT_NS 必然随版本失效。
 * 改为运行时从 kallsyms 取地址调用，完全不引用该符号，modpost 不再检查命名空间。
 */
extern struct file *(*ox_filp_open)(const char *filename, int flags,
				    umode_t mode);
extern int (*ox_filp_close)(struct file *filp, fl_owner_t id);

extern phys_addr_t *ox_memstart_addr;
extern u64 *ox_kimage_voffset;

unsigned long ox_kaddr_lookup_name(const char *name);

int ox_sym_init(void);

#endif
