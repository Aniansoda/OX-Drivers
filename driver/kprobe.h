/* kprobe.h —— kprobe 版 fd 下发（5.10+） */

#ifndef _OX_KPROBE_H_
#define _OX_KPROBE_H_

/* 安装 kprobe，成功返回 0 */
int ox_kprobe_install(void);

/* 卸载 */
void ox_kprobe_remove(void);

/* fd 已交付后停掉探针 */
void ox_kprobe_quiet(void);

#endif