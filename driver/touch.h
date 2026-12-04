/* touch.h —— 触摸设备绑定与 MT 事件注入 */

#ifndef _OX_TOUCH_H_
#define _OX_TOUCH_H_

#include <linux/types.h>

int ox_touch_bind(const char *name);

void ox_touch_unbind(void);

int ox_touch_inject(u8 action, u32 x, u32 y);

#endif
