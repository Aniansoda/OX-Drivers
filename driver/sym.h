/* sym.h —— 内核符号解析 */

#ifndef _OX_SYM_H_
#define _OX_SYM_H_

#include <linux/types.h>
#include <linux/list.h>

extern unsigned long (*ox_kallsyms_lookup_name)(const char *name);

extern unsigned long ox_do_vfs_ioctl;

extern struct list_head *ox_input_dev_list;

extern char *(*ox_file_path)(struct file *filp, char *buf, int buflen);

extern phys_addr_t *ox_memstart_addr;
extern u64 *ox_kimage_voffset;

unsigned long ox_kaddr_lookup_name(const char *name);

int ox_sym_init(void);

#endif
