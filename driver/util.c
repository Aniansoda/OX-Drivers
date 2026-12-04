/* util.c —— 杂项工具 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/random.h>

#include "util.h"

int ox_generate_random_int(int max)
{
	u32 r;

	if (max <= 0)
		return 1;

	get_random_bytes(&r, sizeof(r));
	return (int)(r % (u32)max) + 1;
}
