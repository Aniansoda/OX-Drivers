/* process.h —— 目标进程绑定与模块基址 */

#ifndef _OX_PROCESS_H_
#define _OX_PROCESS_H_

#include <linux/types.h>
#include <linux/sched.h>

int ox_bind_pid(pid_t pid);

void ox_unbind_pid(void);

unsigned long ox_module_base(pid_t pid, const char *module_name);

#endif
