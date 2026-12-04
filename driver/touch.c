/* touch.c —— 触摸设备绑定与 MT 事件注入 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/list.h>
#include <linux/mutex.h>

#include "comm.h"
#include "touch.h"
#include "sym.h"

#define OX_MT_SLOTS 10

#define OX_MT_TRACKING_IDX (ABS_MT_TRACKING_ID - ABS_MT_TOUCH_MAJOR)

int ox_touch_bind(const char *name)
{
	struct list_head *node;
	struct input_dev *idev;

	if (!name || !*name || !ox_input_dev_list)
		return -1;

	list_for_each(node, ox_input_dev_list)
	{
		idev = container_of(node, struct input_dev, node);
		if (!idev->name)
			continue;
		if (!strncmp(idev->name, name, strlen(name)))
		{
			ox_touch_dev = idev;
			return 0;
		}
	}

	return -1;
}

void ox_touch_unbind(void)
{
	ox_touch_dev = NULL;
}

static int ox_find_free_slot(struct input_dev *idev)
{
	int i;

	if (!idev->mt || idev->mt->num_slots <= 0)
		return -1;

	for (i = 0; i < idev->mt->num_slots && i < OX_MT_SLOTS; i++)
	{
		if (idev->mt->slots[i].abs[OX_MT_TRACKING_IDX] < 0)
			return i;
	}

	return -1;
}

int ox_touch_inject(u8 action, u32 x, u32 y)
{
	struct input_dev *idev = ox_touch_dev;
	int slot;

	if (!idev)
		return 0;

	mutex_lock(&ox_touch_lock);

	slot = ox_find_free_slot(idev);
	if (slot < 0)
	{
		mutex_unlock(&ox_touch_lock);
		return 0;
	}

	ox_touch_slot = slot;

	mutex_lock(&ox_coord_lock);

	ox_touch_x = (int)x;
	ox_touch_y = (int)y;

	input_event(idev, EV_ABS, ABS_MT_SLOT, slot);

	if (action)
	{
		ox_touch_down = 1;
		input_mt_report_slot_state(idev, MT_TOOL_FINGER, true);
		input_event(idev, EV_KEY, BTN_TOUCH, 1);
		input_event(idev, EV_ABS, ABS_MT_POSITION_X, x);
		input_event(idev, EV_ABS, ABS_MT_POSITION_Y, y);
		input_event(idev, EV_ABS, ABS_MT_PRESSURE, 0x1e);
		input_event(idev, EV_ABS, ABS_MT_TOUCH_MAJOR, 0x1e);
		input_event(idev, EV_SYN, SYN_REPORT, 0);
	}
	else
	{
		ox_touch_down = 0;
		input_event(idev, EV_KEY, BTN_TOUCH, 0);
		input_mt_report_slot_state(idev, MT_TOOL_FINGER, false);
		input_event(idev, EV_ABS, ABS_MT_TRACKING_ID, -1);
		input_event(idev, EV_SYN, SYN_REPORT, 0);
	}

	mutex_unlock(&ox_coord_lock);
	mutex_unlock(&ox_touch_lock);

	return 1;
}
