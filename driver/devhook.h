/* devhook.h —— /dev/null i_fop 寄生（4.9 ~ 6.18 通用） */

#ifndef _OX_DEVHOOK_H_
#define _OX_DEVHOOK_H_

#define OX_HOOK_PATH "/dev/null"

/*
 * mmap 请求标记：用户 mmap 时把 offset 设成这个值，
 * 用来区分「这是我方的共享页映射」和「普通 /dev/null mmap」。
 * 必须是页对齐。
 */
#define OX_MMAP_MAGIC_OFFSET 0x4F580000UL

int ox_devhook_install(void);
void ox_devhook_remove(void);

#endif