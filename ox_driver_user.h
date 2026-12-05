/*
 * ox_driver_user.h  ——  OX 系列 Android 内核驱动（entryi / XiYue）用户态对接头
 *
 * 逆向来源: OX 目录下 *.ko.sh 尾部内嵌 .ko (ET_REL, AArch64, clang 14)
 *   4.9.186 / 4.14.117 / 4.14.180 / 4.14.186(b,c) / 4.19.81 / 4.19.113(c)
 *   4.19.157(b) / 4.19.191-note12pro-A13 / 5.4.61~256 / 5.4.86~256 / 5.4.147~256
 *   5.10 / 5.10b / 5.10-Pixel / 5.15 / 6.1
 *   OPPO/Realme/一加 4.19.157-A13 / 4.19.191-A13 / 5.4.210-A13 / 5.4.233-A14
 *   xiaomi_sm8350-Voyager
 *
 * 所有版本的命令字与结构布局完全一致（已逐版本反汇编核对 dispatch_ioctl）。
 *
 * 设计要点（逆向结论）:
 *   1) 驱动不注册 /dev 节点、不注册 misc、不留 sysfs。insmod 后模块把自己从
 *      __this_module 链表摘掉（kobject_del + list_del），lsmod 不可见。
 *   2) 打开设备 fd 的唯一方式:
 *      驱动 init 时用 perf_event_create_kernel_counter() 在 do_vfs_ioctl 上
 *      挂了 8 个 PERF_TYPE_BREAKPOINT 执行断点（每个 CPU 一个）。
 *      任何进程调用 ioctl(any_fd, any_cmd, 0x666) 且 x3 寄存器指向用户缓冲时，
 *      断点触发 perf_event_handler()，它在内核里 anon_inode_getfd("...",
 *      &my_fops, NULL, O_RDWR) 造出 fd 并 copy_to_user 回 x3 指向的缓冲。
 *      —— 这一步同时绕开 SELinux 的 device 节点访问限制。
 *   3) mmap 该 fd 得到 0x1000 共享页（ware）。驱动用 remap_pfn_range 把
 *      kmalloc 出来的一页映射给用户，并置 PageReserved。
 *   4) 激活: 共享页 [0]=0, [2..]="1"(vrfy), [0xc]=目标 pid，然后 read(fd,...)。
 *      驱动据此 find_get_pid/get_task_mm 保存 my_mm，置 vertical=1，[1]=0x11。
 *      之后所有 ioctl 才被放行（每个分支都校验 vertical==1 && msg==1）。
 *   5) 内存读写走 ARM64 3 级页表手工遍历 + ioremap_cache，不经过
 *      access_process_vm，因此不受 process_vm_readv 限制，可跨进程/跨 uid。
 *   6) 触摸注入: 先 0x4900 绑定 input_dev（按设备名匹配），再 0x5400 上报
 *      ABS_MT 事件，直接喂给 input 子系统，绕过 InputManager 注入检测。
 *
 * 编译: aarch64-linux-gnu-gcc -static -O2 demo.c -o demo
 * 仅头文件，无 .c 依赖。
 */

#ifndef OX_DRIVER_USER_H
#define OX_DRIVER_USER_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* 1. ioctl 命令字（enum OPERATIONS 的等价物）                          */
/* ------------------------------------------------------------------ */

#define OX_OP_READ_MEM      0x801u   /* 读目标进程虚拟内存            */
#define OX_OP_WRITE_MEM     0x802u   /* 写目标进程虚拟内存            */
#define OX_OP_MODULE_BASE   0x803u   /* 取目标进程模块基址            */
#define OX_OP_TOUCH_UNBIND  0x4500u  /* 解除触摸设备绑定 touch_dev=NULL */
#define OX_OP_TOUCH_BIND    0x4900u  /* 按名字绑定 input_dev          */
#define OX_OP_TOUCH_INJECT  0x5400u  /* 触摸按下/移动/抬起            */
#define OX_OP_RELEASE       0x6b00u  /* 清 PageReserved + kfree 共享页 */

/* 触发 fd 下发的魔数（do_vfs_ioctl 断点匹配 regs->regs[2]） */
/* 回退通道: misc 设备节点 */
#define OX_DEV_OX            "/dev/ox"

#define OX_FD_MAGIC         0x666u

/* 共享页状态字节（ware[1]） */
#define OX_STATE_OK         0x11
#define OX_STATE_FAIL       0x10

/* 共享页内偏移（ware 布局） */
#define OX_SHARED_SIZE      0x1000
#define OX_OFF_FLAG         0x00     /* u8  : 0 = 未激活，可写入        */
#define OX_OFF_STATE        0x01     /* u8  : 驱动回写 0x11/0x10        */
#define OX_OFF_VRFY         0x02     /* char: 必须为 "1"                */
#define OX_OFF_PID          0x0c     /* int : 目标进程 pid              */

/* 触摸 action */
#define OX_TOUCH_UP         0
#define OX_TOUCH_DOWN       1

/* 触摸结构布局选择（见文件末尾说明） */
#define OX_TOUCH_LAYOUT_LEGACY  0   /* 4.x / 5.4 : {u8 action; u32 x; u32 y;} */
#define OX_TOUCH_LAYOUT_MODERN  1   /* 5.10+     : {u32 x; u32 y; u8 action;} */

/* ------------------------------------------------------------------ */
/* 2. 结构体（与驱动 .bss 静态缓冲一一对应）                            */
/* ------------------------------------------------------------------ */

/* 0x801 / 0x802 请求。驱动 copy_from_user 40 (0x28) 字节到 .bss 的 cm[40]，
 * 只用前 0x18：addr@0, buf@8, size@0x10。尾部 0x18..0x27 保留。 */
typedef struct _OX_MEM_REQ
{
    uint64_t addr;      /* 目标进程虚拟地址（0x801 读 / 0x802 写） */
    uint64_t buf;       /* 用户态缓冲区指针                         */
    uint64_t size;      /* 字节数                                   */
    uint64_t reserved[2];
} OX_MEM_REQ, *POX_MEM_REQ;

/* 0x803 请求。驱动 copy 0x18 字节到 mb[24]，名字另 copy 0x31 字节到 name[50]。 */
typedef struct _OX_MODULE_REQ
{
    int32_t  pid;       /* 目标进程 pid                             */
    uint32_t pad;
    uint64_t name;      /* const char* 模块名（如 "libUE4.so"）      */
    uint64_t base;      /* 输出: 模块基址（驱动回写）                */
} OX_MODULE_REQ, *POX_MODULE_REQ;

/* 0x4900 请求。驱动 copy 0x2c (44) 字节到 tc[44]，按名字 strncmp 匹配。 */
typedef struct _OX_TOUCH_BIND_REQ
{
    char name[44];      /* input_dev->name，例如 "fts_ts" / "sec_touchscreen" */
} OX_TOUCH_BIND_REQ, *POX_TOUCH_BIND_REQ;

/* 0x5400 请求。驱动 copy 0x2c (44) 字节到 tc[44]，只读前 9 字节。
 * LEGACY: offset 0 = u8 action, 1 = u32 x, 5 = u32 y （packed，ldur 未对齐读）
 * MODERN: offset 0 = u32 x, 4 = u32 y, 8 = u8 action
 * 用下面的宏按内核版本二选一。 */
#pragma pack(push, 1)
typedef struct _OX_TOUCH_REQ_LEGACY
{
    uint8_t  action;
    uint32_t x;
    uint32_t y;
    uint8_t  tail[35];  /* 填满 44 字节，驱动会整块 copy */
} OX_TOUCH_REQ_LEGACY;

typedef struct _OX_TOUCH_REQ_MODERN
{
    uint32_t x;
    uint32_t y;
    uint8_t  action;
    uint8_t  tail[35];
} OX_TOUCH_REQ_MODERN;
#pragma pack(pop)

/* fd 下发请求（0x14 = 20 字节）。x3 指向它。 */
typedef struct _OX_FD_REQ
{
    int32_t fd;         /* 输出: 驱动 fd */
    uint8_t pad[16];
} OX_FD_REQ, *POX_FD_REQ;

/* ------------------------------------------------------------------ */
/* 3. 底层 syscall：带 x3 的 ioctl                                     */
/* ------------------------------------------------------------------ */

/*
 * 驱动断点匹配的是 pt_regs->regs[2] == 0x666 且 regs[3] = 用户指针。
 * glibc 的 syscall() 不保证 x3 原样进入内核，所以这里手写 svc。
 */
static inline long ox_ioctl_x3(int fd, unsigned long cmd, unsigned long arg,
                               void *x3_ptr)
{
#if defined(__aarch64__)
    register long x0 asm("x0") = (long)fd;
    register long x1 asm("x1") = (long)cmd;
    register long x2 asm("x2") = (long)arg;
    register long x3 asm("x3") = (long)x3_ptr;
    register long x8 asm("x8") = (long)__NR_ioctl;

    asm volatile("svc #0"
                 : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3), "r"(x8)
                 : "memory");
    return x0;
#else
    (void)x3_ptr;
    return syscall(__NR_ioctl, fd, cmd, arg);
#endif
}

/* 普通 ioctl（不碰 x3），用于 0x801/0x802/0x803/0x4500/0x4900/0x5400/0x6b00 */
static inline long ox_ioctl(int fd, unsigned long cmd, void *arg)
{
    return ox_ioctl_x3(fd, cmd, (unsigned long)arg, NULL);
}

/* ------------------------------------------------------------------ */
/* 4. 获取驱动 fd                                                      */
/* ------------------------------------------------------------------ */

/*
 * 任取一个可用的 fd（/dev/null、socket 都行），调 ioctl(fd, 0, 0x666)，
 * 断点命中后驱动把新建的 anon-inode fd 写进 req->fd 并返回。
 * 成功返回 >= 0 的驱动 fd，失败返回 -1。
 */
static inline int ox_open(int any_fd)
{
    OX_FD_REQ req;
    memset(&req, 0, sizeof(req));
    req.fd = -1;

    /*
     * 驱动侧协议（4.x perf / 5.10+ kprobe 一致）：
     *   ioctl(anyfd, 0x666, &req)
     * 4.x/5.10 挂在 do_vfs_ioctl(filp,fd,cmd,arg) -> x2=cmd, x3=arg
     * 5.15+ 挂在 el0_svc_common -> 用户 regs[1]=cmd, regs[2]=arg
     */
    long r = ox_ioctl_x3(any_fd, OX_FD_MAGIC, (unsigned long)&req, NULL);
    (void)r;
    if (req.fd < 0)
        return -1;
    return req.fd;
}


/* ================= io_uring_enter 寄生通道 =================
 *
 * 驱动用 kretprobe 挂在 __arm64_sys_io_uring_enter 上, 在这次 syscall
 * 返回时读一次 argp 缓冲。所以只要调一次 io_uring_enter 并把载荷放进
 * argp, 驱动就能拿到命令 —— 不需要 socket、不需要设备节点。
 *
 * syscall 本身成功与否不影响: fd 传 -1 让它直接返回 EBADF 也可以,
 * 驱动是在返回点读我们自己的用户内存。
 */

struct ox_uring_hdr {
    uint8_t  m[4];
    uint32_t seq;
    uint32_t op;
    uint64_t arg;
    uint32_t sum;
} __attribute__((packed));

#define OX_URING_HDR_LEN 24

/* 通道探测命令与应答值, 必须与驱动 comm.h 一致 */
#define OX_OP_PING    0x7f00u
#define OX_PING_REPLY 0x4F585052u   /* "OXPR" */

static inline uint32_t ox_uring_sum(const struct ox_uring_hdr *h)
{
    return (uint32_t)h->seq * 0x9E3779B1u ^ (uint32_t)h->op ^
           (uint32_t)(h->arg >> 32) ^ (uint32_t)h->arg;
}

/*
 * op  使用 OX_OP_* (0x801 / 0x802 / 0x803 / 0x4500 / 0x4900 / 0x5400 / 0x6b00)
 * arg 是对应参数结构体的用户态地址, 驱动内部自己 copy_from_user
 * 返回驱动处理结果 (0 成功, 负值失败)
 */
static inline long ox_uring_raw(unsigned int op, unsigned long arg)
{
    struct ox_uring_hdr h;
    static uint32_t g_seq;
    long r;

    h.m[0] = 'O';
    h.m[1] = 'X';
    h.m[2] = 'N';
    h.m[3] = 'T';
    h.seq  = ++g_seq;
    h.op   = op;
    h.arg  = (uint64_t)arg;
    h.sum  = ox_uring_sum(&h);

    /* __NR_io_uring_enter = 426 (arm64); IORING_ENTER_EXT_ARG = 8.
     * fd 传 -1: 内核会直接返回 EBADF, 但驱动是在 syscall 返回点读我们
     * 自己的用户内存, 所以照样能取到载荷。 */
    r = syscall(426, -1, 0, 0, 8, &h, (unsigned long)sizeof(h));
    (void)r;

    return (long)h.arg;
}

/* 兼容旧名字 */
static inline long ox_uring_call(unsigned int op, unsigned long arg)
{
    return ox_uring_raw(op, arg);
}

#define OX_CHAN_PROBE 0
#define OX_CHAN_URING 1

/*
 * 选通道: 只做判断, 不打印任何东西。
 *   1. uname 拿内核版本, < 5.7 直接走原版探针方案
 *   2. >= 5.7 再向驱动发一次 PING, 看 uring 通道是否真的注册上了
 *      (CONFIG_IO_URING 关掉时驱动挂不上探针, PING 就没有应答)
 * 结果缓存, 每个进程只探测一次。
 */
static inline int ox_chan_detect(void)
{
    static int cached = -1;
    struct utsname u;
    int maj = 0, min = 0;

    if (cached >= 0)
        return cached;

    cached = OX_CHAN_PROBE;

    if (uname(&u) == 0 &&
        sscanf(u.release, "%d.%d", &maj, &min) == 2 &&
        (maj > 5 || (maj == 5 && min >= 7))) {
        if ((uint32_t)ox_uring_raw(OX_OP_PING, 0) == (uint32_t)OX_PING_REPLY)
            cached = OX_CHAN_URING;
    }

    return cached;
}

/*
 * 统一入口: 按探测结果自动选通道。
 * fd 只在 PROBE 通道用得到 (原版探针下发的 fd), uring 通道忽略它。
 */
static inline long ox_call(int fd, unsigned int op, unsigned long arg)
{
    if (ox_chan_detect() == OX_CHAN_URING)
        return ox_uring_raw(op, arg);

    return (long)ioctl(fd, op, arg);
}

/* 主路径：直接打开 misc 设备（稳定，不依赖任何内核 hook） */
static inline int ox_open_dev(const char *path)
{
    return open(path ? path : OX_DEV_OX, O_RDWR);
}

/* 回退路径：用探针下发 fd（需 insmod ox_arm=1） */
static inline int ox_open_self(void)
{
    int fd = ox_open_dev(OX_DEV_OX);
    if (fd >= 0)
        return fd;

    int t = open("/dev/null", O_RDONLY);
    if (t < 0)
        return -1;
    fd = ox_open(t);
    close(t);
    return fd;
}

/* ------------------------------------------------------------------ */
/* 5. 激活：mmap 共享页 + 写校验字 + read()                             */
/* ------------------------------------------------------------------ */

typedef struct _OX_CTX
{
    int      fd;
    uint8_t *shared;    /* 0x1000 共享页 */
    pid_t    pid;
} OX_CTX, *POX_CTX;

/*
 * 完整初始化序列:
 *   ox_open -> mmap -> 写 [0]=0,[2..]="1",[0xc]=pid -> read()
 * 成功返回 0。
 */
static inline int ox_attach(OX_CTX *ctx, int any_fd, pid_t target_pid)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->fd = -1;
    ctx->pid = target_pid;

    int fd = ox_open(any_fd);
    if (fd < 0)
        return -1;

    void *p = mmap(NULL, OX_SHARED_SIZE, PROT_READ | PROT_WRITE,
                   MAP_SHARED, fd, 0);
    if (p == MAP_FAILED)
    {
        close(fd);
        return -1;
    }

    uint8_t *s = (uint8_t *)p;
    memset(s, 0, 0x20);
    s[OX_OFF_FLAG] = 0;             /* 未激活 */
    s[OX_OFF_VRFY] = '1';           /* vrfy 校验串 */
    s[OX_OFF_VRFY + 1] = '\0';
    *(int32_t *)(s + OX_OFF_PID) = (int32_t)target_pid;

    /* read() 触发激活；驱动把 my_mm 指向目标进程并置 vertical=1 */
    char dummy[8];
    ssize_t n = read(fd, dummy, sizeof(dummy));
    (void)n;

    if (s[OX_OFF_STATE] != OX_STATE_OK)
    {
        munmap(p, OX_SHARED_SIZE);
        close(fd);
        return -1;
    }

    ctx->fd = fd;
    ctx->shared = s;
    return 0;
}

static inline void ox_detach(OX_CTX *ctx)
{
    if (ctx->shared)
    {
        /* 0x6b00: ClearPageReserved + kfree(ware) */
        ox_ioctl(ctx->fd, OX_OP_RELEASE, NULL);
        munmap(ctx->shared, OX_SHARED_SIZE);
        ctx->shared = NULL;
    }
    if (ctx->fd >= 0)
    {
        close(ctx->fd);
        ctx->fd = -1;
    }
}

/* ------------------------------------------------------------------ */
/* 6. 内存读写                                                         */
/* ------------------------------------------------------------------ */

/* 0x801: 从目标进程 va 读 size 字节到 buf。成功返回 0。 */
static inline int ox_read_mem(int fd, uint64_t va, void *buf, size_t size)
{
    OX_MEM_REQ req;
    memset(&req, 0, sizeof(req));
    req.addr = va;
    req.buf = (uint64_t)(uintptr_t)buf;
    req.size = size;
    return (int)ox_ioctl(fd, OX_OP_READ_MEM, &req);
}

/* 0x802: 把 buf 的 size 字节写到目标进程 va。成功返回 0。 */
static inline int ox_write_mem(int fd, uint64_t va, const void *buf, size_t size)
{
    OX_MEM_REQ req;
    memset(&req, 0, sizeof(req));
    req.addr = va;
    req.buf = (uint64_t)(uintptr_t)buf;
    req.size = size;
    return (int)ox_ioctl(fd, OX_OP_WRITE_MEM, &req);
}

/*
 * 跨页读写：驱动内部单次只翻译一个页（translate_linear_address 用
 * va 的页表项 + 页内偏移），跨页会读错页，所以按页边界切分。
 */
static inline int ox_read_mem_ex(int fd, uint64_t va, void *buf, size_t size)
{
    uint8_t *p = (uint8_t *)buf;
    while (size)
    {
        size_t page_left = 0x1000 - (va & 0xFFF);
        size_t n = size < page_left ? size : page_left;
        if (ox_read_mem(fd, va, p, n) != 0)
            return -1;
        va += n;
        p += n;
        size -= n;
    }
    return 0;
}

static inline int ox_write_mem_ex(int fd, uint64_t va, const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    while (size)
    {
        size_t page_left = 0x1000 - (va & 0xFFF);
        size_t n = size < page_left ? size : page_left;
        if (ox_write_mem(fd, va, p, n) != 0)
            return -1;
        va += n;
        p += n;
        size -= n;
    }
    return 0;
}

/* 标量便捷封装 */
static inline int ox_read_u8(int fd, uint64_t va, uint8_t *out)
{ return ox_read_mem(fd, va, out, 1); }

static inline int ox_read_u16(int fd, uint64_t va, uint16_t *out)
{ return ox_read_mem(fd, va, out, 2); }

static inline int ox_read_u32(int fd, uint64_t va, uint32_t *out)
{ return ox_read_mem(fd, va, out, 4); }

static inline int ox_read_u64(int fd, uint64_t va, uint64_t *out)
{ return ox_read_mem(fd, va, out, 8); }

static inline int ox_read_f32(int fd, uint64_t va, float *out)
{ return ox_read_mem(fd, va, out, 4); }

static inline int ox_write_u8(int fd, uint64_t va, uint8_t v)
{ return ox_write_mem(fd, va, &v, 1); }

static inline int ox_write_u16(int fd, uint64_t va, uint16_t v)
{ return ox_write_mem(fd, va, &v, 2); }

static inline int ox_write_u32(int fd, uint64_t va, uint32_t v)
{ return ox_write_mem(fd, va, &v, 4); }

static inline int ox_write_u64(int fd, uint64_t va, uint64_t v)
{ return ox_write_mem(fd, va, &v, 8); }

static inline int ox_write_f32(int fd, uint64_t va, float v)
{ return ox_write_mem(fd, va, &v, 4); }

/* 读 C 字符串（遇到 \0 或 max 停止） */
static inline int ox_read_cstr(int fd, uint64_t va, char *out, size_t max)
{
    size_t i = 0;
    while (i + 1 < max)
    {
        char c;
        if (ox_read_mem(fd, va + i, &c, 1) != 0)
            return -1;
        out[i++] = c;
        if (c == '\0')
            return 0;
    }
    out[max - 1] = '\0';
    return 0;
}

/* ------------------------------------------------------------------ */
/* 7. 模块基址                                                         */
/* ------------------------------------------------------------------ */

/*
 * 0x803: 遍历目标进程 mm->mmap 链表，用 file_path() 取每个 vma 的路径，
 * 取 basename 后 strcmp 用户给的名字，命中返回 vma->vm_start。
 * 返回 0 表示成功（base 写入 *out），-1 表示没找到。
 */
static inline int ox_module_base(int fd, pid_t pid, const char *name, uint64_t *out)
{
    OX_MODULE_REQ req;
    memset(&req, 0, sizeof(req));
    req.pid = (int32_t)pid;
    req.name = (uint64_t)(uintptr_t)name;
    req.base = 0;

    long r = ox_ioctl(fd, OX_OP_MODULE_BASE, &req);
    if (out)
        *out = req.base;
    return (int)r;
}

/* ------------------------------------------------------------------ */
/* 8. 触摸注入                                                         */
/* ------------------------------------------------------------------ */

/* 0x4900: 绑定 input 设备（名字必须与 /proc/bus/input/devices 的 Name 一致） */
static inline int ox_touch_bind(int fd, const char *dev_name)
{
    OX_TOUCH_BIND_REQ req;
    memset(&req, 0, sizeof(req));
    strncpy(req.name, dev_name, sizeof(req.name) - 1);
    return (int)ox_ioctl(fd, OX_OP_TOUCH_BIND, &req);
}

/* 0x4500: 解绑 */
static inline int ox_touch_unbind(int fd)
{
    return (int)ox_ioctl(fd, OX_OP_TOUCH_UNBIND, NULL);
}

/*
 * 0x5400: 上报一次触摸。
 *   action = OX_TOUCH_DOWN(1) 按下/移动，OX_TOUCH_UP(0) 抬起
 * 驱动内部:
 *   按下 -> EV_ABS/ABS_MT_SLOT, input_mt_report_slot_state(1),
 *           EV_KEY/BTN_TOUCH=1, ABS_MT_POSITION_X/Y,
 *           ABS_MT_PRESSURE=30, ABS_MT_TOUCH_MAJOR=30, SYN_REPORT
 *   抬起 -> EV_ABS/ABS_MT_SLOT, BTN_TOUCH=0,
 *           input_mt_report_slot_state(0), ABS_MT_TRACKING_ID=-1, SYN_REPORT
 * 成功返回 0。
 */
static inline int ox_touch_inject(int fd, int action, uint32_t x, uint32_t y,
                                  int layout)
{
    if (layout == OX_TOUCH_LAYOUT_MODERN)
    {
        OX_TOUCH_REQ_MODERN req;
        memset(&req, 0, sizeof(req));
        req.x = x;
        req.y = y;
        req.action = (uint8_t)action;
        return (int)ox_ioctl(fd, OX_OP_TOUCH_INJECT, &req);
    }
    else
    {
        OX_TOUCH_REQ_LEGACY req;
        memset(&req, 0, sizeof(req));
        req.action = (uint8_t)action;
        req.x = x;
        req.y = y;
        return (int)ox_ioctl(fd, OX_OP_TOUCH_INJECT, &req);
    }
}

static inline int ox_touch_down(int fd, uint32_t x, uint32_t y, int layout)
{
    return ox_touch_inject(fd, OX_TOUCH_DOWN, x, y, layout);
}

static inline int ox_touch_move(int fd, uint32_t x, uint32_t y, int layout)
{
    return ox_touch_inject(fd, OX_TOUCH_DOWN, x, y, layout);
}

static inline int ox_touch_up(int fd, uint32_t x, uint32_t y, int layout)
{
    return ox_touch_inject(fd, OX_TOUCH_UP, x, y, layout);
}

/* ------------------------------------------------------------------ */
/* 9. 高阶封装                                                         */
/* ------------------------------------------------------------------ */

/* 读指针链: 依次解引用 n 层，最后读 size 字节 */
static inline int ox_read_ptr_chain(int fd, uint64_t base,
                                    const uint64_t *offsets, int n,
                                    void *out, size_t size)
{
    uint64_t cur = base;
    for (int i = 0; i < n; i++)
    {
        if (ox_read_u64(fd, cur + offsets[i], &cur) != 0)
            return -1;
        if (cur == 0)
            return -1;
    }
    return ox_read_mem_ex(fd, cur, out, size);
}

/* 世界坐标/向量批量读: 连续 n 个 float */
static inline int ox_read_floats(int fd, uint64_t va, float *out, int n)
{
    return ox_read_mem_ex(fd, va, out, sizeof(float) * (size_t)n);
}

#ifdef __cplusplus
}
#endif

#endif /* OX_DRIVER_USER_H */

/*
 * ============================ 使用示例 ============================
 *
 *   #include "ox_driver_user.h"
 *
 *   OX_CTX ctx;
 *   if (ox_attach(&ctx, open("/dev/null", O_RDONLY), target_pid) != 0) {
 *       perror("attach");            // 驱动没刷入 / 内核版本不匹配
 *       return -1;
 *   }
 *
 *   uint64_t base = 0;
 *   ox_module_base(ctx.fd, target_pid, "libUE4.so", &base);
 *
 *   uint64_t hp = 0;
 *   uint64_t offs[] = { 0x0F2A1C40, 0x18, 0x2B0, 0x8 };
 *   ox_read_ptr_chain(ctx.fd, base, offs, 4, &hp, sizeof(hp));
 *
 *   ox_write_u32(ctx.fd, hp, 100);
 *
 *   ox_touch_bind(ctx.fd, "fts_ts");
 *   ox_touch_down(ctx.fd, 540, 1200, OX_TOUCH_LAYOUT_LEGACY);
 *   usleep(50000);
 *   ox_touch_up(ctx.fd, 540, 1200, OX_TOUCH_LAYOUT_LEGACY);
 *
 *   ox_detach(&ctx);
 *
 * ======================= 触摸布局选择说明 =======================
 * 4.14 / 4.19 / 5.4 版本 dispatch_ioctl 的 0x5400 分支汇编为:
 *      ldrb  w0, [tc]        ; action
 *      ldur  w1, [tc, #1]    ; x
 *      ldur  w2, [tc, #5]    ; y
 *   => packed { u8 action; u32 x; u32 y; }  → 用 OX_TOUCH_LAYOUT_LEGACY
 *
 * 5.10 / 5.15 版本汇编为:
 *      ldp   w21, w20, [tc]  ; x, y
 *      ldrb  w22, [tc, #8]   ; action
 *   => { u32 x; u32 y; u8 action; }        → 用 OX_TOUCH_LAYOUT_MODERN
 *
 * 6.1 版本 CFI 加固后分支被拆散，语义同 5.10，用 MODERN。
 * 不确定时先试 LEGACY：按下后看触摸是否落在预期坐标，不对再换 MODERN。
 */
