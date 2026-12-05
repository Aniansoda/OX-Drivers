/* comm.h —— OX 驱动公共定义：命令字、请求结构、全局变量声明 */

#ifndef _OX_COMM_H_
#define _OX_COMM_H_

#include <linux/types.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/mutex.h>
#include <linux/input.h>

#define OX_OP_READ_MEM      0x801u
#define OX_OP_WRITE_MEM     0x802u
#define OX_OP_MODULE_BASE   0x803u
#define OX_OP_TOUCH_UNBIND  0x4500u
#define OX_OP_TOUCH_BIND    0x4900u
#define OX_OP_TOUCH_INJECT  0x5400u
/* 通道探测: 不改任何状态, 只回一个固定值, 用于用户态静默判断 uring 是否可用 */
#define OX_OP_PING          0x7f00
#define OX_PING_REPLY       0x4F585052u	/* "OXPR" */

#define OX_OP_RELEASE       0x6b00u

#define OX_FD_MAGIC         0x666u

#define OX_STATE_OK         0x11
#define OX_STATE_FAIL       0x10

#define OX_SHARED_SIZE      0x1000
#define OX_OFF_FLAG         0x00
#define OX_OFF_STATE        0x01
#define OX_OFF_VRFY         0x02
#define OX_OFF_PID          0x0c

#define OX_TOUCH_UP         0
#define OX_TOUCH_DOWN       1

typedef struct _OX_MEM_REQ
{
	u64 addr;
	u64 buf;
	u64 size;
	u64 reserved[2];
} OX_MEM_REQ, *POX_MEM_REQ;

typedef struct _OX_MODULE_REQ
{
	s32 pid;
	u32 pad;
	u64 name;
	u64 base;
} OX_MODULE_REQ, *POX_MODULE_REQ;

typedef struct _OX_TOUCH_BIND
{
	char name[44];
} OX_TOUCH_BIND, *POX_TOUCH_BIND;

typedef struct _OX_TOUCH_REQ
{
	u8 raw[44];
} OX_TOUCH_REQ, *POX_TOUCH_REQ;

typedef struct _OX_FD_REQ
{
	s32 fd;
	u8 pad[16];
} OX_FD_REQ, *POX_FD_REQ;

extern int ox_vertical;

extern int ox_msg;

extern struct mm_struct *ox_mm;

extern u8 *ox_shared;

extern struct input_dev *ox_touch_dev;

extern struct mutex ox_touch_lock;

extern struct mutex ox_coord_lock;

extern int ox_touch_x;
extern int ox_touch_y;

extern u8 ox_touch_down;

extern int ox_touch_slot;

extern char ox_name_buf[50];

extern char ox_tc[44];
extern char ox_cm[40];
extern char ox_mb[24];

extern int ox_fd;

extern const struct file_operations ox_fops;

#endif
