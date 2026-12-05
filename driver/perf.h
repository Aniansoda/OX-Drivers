/* perf.h —— do_vfs_ioctl 硬件断点与 fd 下发 */

#ifndef _OX_PERF_H_
#define _OX_PERF_H_

#include <linux/types.h>
#include <linux/perf_event.h>

int ox_perf_install(void);

/* 激活后停掉计数，避免每次 ioctl 都触发 debug exception */
void ox_perf_quiet(void);

void ox_perf_remove(void);

void ox_perf_handler(struct perf_event *event, struct perf_sample_data *data,
		     struct pt_regs *regs);

#endif
