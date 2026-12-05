/*
 * diag.c —— 最小诊断模块
 *
 * 除两句 printk 外什么都不做: 无参数、无全局状态、不碰任何内核结构。
 * 用途: 在设备上把"内核加载模块这条链路"与"OX 驱动本体"分开验证。
 *   - 不改 vermagic 直接 insmod -> 应干净报 version magic 错误, 绝不该重启
 *   - 过 fixvermagic 后 insmod     -> 应加载成功并打印 init reached
 * 任何一步重启, 问题都在加载链路本身, 与驱动代码无关。
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

static int __init oxdiag_init(void)
{
	printk(KERN_EMERG "oxdiag: init reached, loading path is fine\n");
	return 0;
}

static void __exit oxdiag_exit(void)
{
	printk(KERN_EMERG "oxdiag: exit\n");
}

module_init(oxdiag_init);
module_exit(oxdiag_exit);

MODULE_LICENSE("GPL");