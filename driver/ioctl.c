/* ioctl.c —— 命令分发 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/string.h>

#include "comm.h"
#include "compat.h"
#include "ioctl.h"
#include "memory.h"
#include "process.h"
#include "touch.h"
#include "sharemem.h"

static long ox_do_mem(unsigned int cmd, unsigned long arg)
{
	OX_MEM_REQ req;
	int ok;

	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -1;

	if (cmd == OX_OP_READ_MEM)
		ok = ox_read_mem(req.addr, (void __user *)req.buf, req.size);
	else
		ok = ox_write_mem(req.addr, (const void __user *)req.buf, req.size);

	return ok ? 0 : -1;
}

static long ox_do_module(unsigned long arg)
{
	OX_MODULE_REQ req;

	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -1;

	if (copy_from_user(ox_name_buf, (void __user *)req.name,
			   sizeof(ox_name_buf)))
		return -1;

	ox_name_buf[sizeof(ox_name_buf) - 1] = '\0';

	req.base = ox_module_base(req.pid, ox_name_buf);
	if (copy_to_user((void __user *)arg, &req, sizeof(req)))
		return -1;

	return 0;
}

static long ox_do_touch_bind(unsigned long arg)
{
	if (copy_from_user(ox_tc, (void __user *)arg, sizeof(ox_tc)))
		return -1;

	ox_tc[sizeof(ox_tc) - 1] = '\0';

	return ox_touch_bind(ox_tc) == 0 ? 0 : -1;
}

static long ox_do_touch_inject(unsigned long arg)
{
	u8 action;
	u32 x, y;

	if (copy_from_user(ox_tc, (void __user *)arg, sizeof(ox_tc)))
		return -1;

#if OX_TOUCH_LAYOUT == 1
	memcpy(&x, ox_tc + 0, sizeof(x));
	memcpy(&y, ox_tc + 4, sizeof(y));
	action = ox_tc[8];
#else
	action = ox_tc[0];
	memcpy(&x, ox_tc + 1, sizeof(x));
	memcpy(&y, ox_tc + 5, sizeof(y));
#endif

	return ox_touch_inject(action, x, y) ? 0 : -1;
}

long ox_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	/* 探测请求: 任何时候都应答, 且不改变驱动状态 */
	if (cmd == OX_OP_PING)
		return OX_PING_REPLY;

	if (ox_vertical != 1)
		return -1;

	switch (cmd)
	{
	case OX_OP_READ_MEM:
	case OX_OP_WRITE_MEM:
		if (ox_msg != 1)
			return -1;
		return ox_do_mem(cmd, arg);

	case OX_OP_MODULE_BASE:
		if (ox_msg != 1)
			return -1;
		return ox_do_module(arg);

	case OX_OP_TOUCH_BIND:
		if (ox_msg != 1)
			return -1;
		return ox_do_touch_bind(arg);

	case OX_OP_TOUCH_INJECT:
		if (ox_msg != 1)
			return -1;
		return ox_do_touch_inject(arg);

	case OX_OP_TOUCH_UNBIND:
		if (ox_msg != 1)
			return -1;
		ox_touch_unbind();
		return 0;

	case OX_OP_RELEASE:
		if (ox_msg != 1)
			return -1;
		ox_unbind_pid();
		ox_shared_free();
		return 0;

	default:
		return -1;
	}
}

long ox_compat_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	return ox_ioctl(file, cmd, arg);
}
