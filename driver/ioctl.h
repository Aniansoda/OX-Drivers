/* ioctl.h —— 命令分发 */

#ifndef _OX_IOCTL_H_
#define _OX_IOCTL_H_

#include <linux/types.h>
#include <linux/fs.h>

long ox_ioctl(struct file *file, unsigned int cmd, unsigned long arg);

long ox_compat_ioctl(struct file *file, unsigned int cmd, unsigned long arg);

#endif
