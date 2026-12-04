/*
 * ox_driver_reversed.c —— OX / entryi / XiYue Android 内核驱动源码还原
 *
 * 目标样本: OX/4.14.117.ko.sh 尾部内嵌 entryi.ko (ET_REL AArch64, clang 14)
 *           OX/5.10/*.ko.sh、OX/5.4/*.ko.sh、OX/6.1/*.ko.sh 等 25 个变体
 *
 * 还原方法: .symtab 完整（未 strip）→ 按符号边界逐函数反汇编（capstone）
 *           → 重定位表还原全局变量/外部符号 → 数据流还原结构体
 *
 * 说明: 这是「反编译等价源码」，逻辑与偏移与原二进制一一对应，为可读性做了
 *       命名与格式化；标注 [0xXXXX] 的行对应原 .text 偏移，便于比对。
 *       编译需要 4.14 GKI 内核树（arm64），仅作研究/对拍用途。
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/pid.h>
#include <linux/mutex.h>
#include <linux/random.h>
#include <linux/io.h>
#include <linux/vmalloc.h>
#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/kallsyms.h>
#include <linux/version.h>
#include <linux/page-flags.h>
#include <linux/kobject.h>

/* ================================================================== */
/* 全局变量（.bss / .data，偏移与符号表一致）                          */
/* ================================================================== */

static int tg;                              /* .bss 0x00  perf 完成标志 */
static u8 isdown;                           /* .data 0x04 触摸按下状态  */
static int current_slot;                    /* .data 0x08 当前 slot     */
static char vrfy[2] = "1";                  /* .data 0x0c 激活校验串    */
static int israndomed;                      /* .bss 0x10               */
static int msg;                             /* .bss 0x14  激活标志      */
static int vertical;                        /* .bss 0x18  总开关        */
static int current_touchx;                  /* .bss 0x1c               */
static int current_touchy;                  /* .bss 0x20               */
static struct mm_struct *my_mm;             /* .bss 0x28  目标进程 mm   */
static struct input_dev *dev;               /* .bss 0x30               */
static struct list_head *input_dev_list;    /* .bss 0x38               */
static u8 *ware;                            /* .bss 0x40  共享页        */
static struct list_head *pos;               /* .bss 0x48               */
static struct file_operations *old_custom_fops; /* .bss 0x50           */
static unsigned long (*my_kallsyms_lookup_name)(const char *); /* .bss 0x58 */
static void *映射区;                        /* .bss 0x60               */
static struct perf_event *event;            /* .bss 0x68               */
static struct completion cm;                /* .bss 0x70 (40B)         */
static struct mutex mb;                     /* .bss 0x98 (24B)         */
static char name[50];                       /* .bss 0xb0  模块名缓冲    */
static char tc[44];                         /* .bss 0xe4  触摸/设备缓冲 */
static unsigned long addr;                  /* .data 0x100 do_vfs_ioctl */
static struct mutex touch_mutex;            /* .bss 0x108              */
static struct input_dev *touch_dev;         /* .bss 0x110              */
static int active_touch_ids[10];            /* .bss 0x118              */
static int cf[5];                           /* .bss 0x130              */

static int filedescription = -1;            /* .data 0x00 anon fd       */

static struct file_operations my_fops;      /* .data 0x10 (240B)        */

/* ================================================================== */
/* 用户请求结构（与用户态 ox_driver_user.h 一一对应）                  */
/* ================================================================== */

#ifndef OX_TOUCH_LAYOUT
#define OX_TOUCH_LAYOUT 0   /* 0 = 4.x/5.4 legacy, 1 = 5.10+ modern */
#endif

typedef struct
{
    u64 addr;
    u64 buf;
    u64 size;
    u64 reserved[2];
} OX_MEM_REQ;

typedef struct
{
    int32_t pid;
    u32 pad;
    u64 name;
    u64 base;
} OX_MODULE_REQ;

/* ================================================================== */
/* 1. kallsyms_lookup_name 暴力定位  [.text 0x0000, 252 字节]           */
/* ================================================================== */
/*
 * 4.14+ 内核不再导出 kallsyms_lookup_name。这里用「sprint_symbol 反查」：
 * 以 sprint_symbol 自身地址所在的 1GB 区域基址为起点，每次 +4 字节，
 * 用 sprint_symbol 把该地址解析成 "名字+偏移"，与目标串比较。
 * 命中返回符号地址。
 *
 * 原汇编:
 *   kmem_cache_alloc_trace(kmalloc_caches[8], 0x140c0, 0xff)  // 255 字节
 *   strcpy(buf, "kallsyms_lookup_name"); strcat(buf, "+0x0");
 *   start = sprint_symbol & 0xffffffffff000000;
 *   for (i = 0; i < 0x400000; i++, start += 4)
 *       if (!strncmp(sprint_symbol(buf, start), buf, strlen(buf))) return start;
 */
static unsigned long kaddr_lookup_name(const char *name)
{
    char *buf;
    char *needle;
    unsigned long start, found = 0;
    int i;

    buf = kmalloc(0xff, GFP_KERNEL);
    needle = kmalloc(strlen(name) + 5, GFP_KERNEL);
    if (!buf || !needle)
        goto out;

    strcpy(needle, name);
    strcat(needle, "+0x0");

    start = (unsigned long)sprint_symbol & 0xffffffffff000000UL;
    for (i = 0; i < 0x400000; i++, start += 4)
    {
        sprint_symbol(buf, start);
        if (!strncmp(buf, needle, strlen(needle)))
        {
            found = start;
            break;
        }
    }

out:
    kfree(buf);
    kfree(needle);
    return found;
}

/* ================================================================== */
/* 2. 随机数  [.text 0x00fc, 124 字节]                                 */
/* ================================================================== */
/* 返回 1..max 的随机数（用于随机模块名等） */
static int generate_random_int(int max)
{
    u32 r;
    get_random_bytes(&r, sizeof(r));
    return (int)(r % (u32)max) + 1;
}

/* ================================================================== */
/* 3. 虚拟地址 → 物理地址（ARM64 3 级页表，39 位 VA）  [0x0178]         */
/* ================================================================== */
/*
 * mm->pgd 偏移 0x48（4.14 struct mm_struct）。
 * pgd 索引 = va[38:30]，pmd 索引 = va[29:21]，pte 索引 = va[20:12]。
 * 表项地址是物理地址，代码用 (pa - memstart_addr) | PAGE_OFFSET 转内核虚拟。
 * PTE 有效位 bit10 (0x400)。
 */
static u64 translate_linear_address(struct mm_struct *mm, u64 va)
{
    u64 *pgd, pud, pmd, pte;
    u64 pmd_va, pte_va;

    if (!mm || !mm->pgd)
        return 0;

    pgd = (u64 *)mm->pgd;
    pud = pgd[(va >> 30) & 0x1ff];
    if (!(pud & 1))
        return 0;

    pmd_va = ((pud & 0x3ffffff000UL) | ((va >> 18) & 0xff8))
             - memstart_addr;
    pmd_va |= 0xffffffc000000000UL;
    pmd = *(u64 *)pmd_va;
    if (!pmd)
        return 0;

    pte_va = (((pmd & 0x3ffffff000UL) | ((va >> 9) & 0xff8))
              - memstart_addr);
    pte_va |= 0xffffffc000000000UL;
    pte = *(u64 *)pte_va;
    if (!(pte & (1UL << 10)))
        return 0;

    return (pte & 0xfffffffff000UL) | (va & 0xfff);
}

/* ================================================================== */
/* 4. gettaskmm  [.text 0x0200, 72 字节]                               */
/* ================================================================== */
static int gettaskmm(pid_t pid)
{
    struct pid *p;
    struct task_struct *task;
    struct mm_struct *mm;

    p = find_get_pid(pid);
    if (!p)
        return 0;
    task = get_pid_task(p, PIDTYPE_PID);
    if (!task)
        return 0;
    mm = get_task_mm(task);
    my_mm = mm;
    if (!mm)
        return 0;
    mmput(mm);
    return 1;
}

/* ================================================================== */
/* 5. 物理内存读  [.text 0x0248, 184 字节]                             */
/* ================================================================== */
/* ioremap_cache 映射后 copy_to_user。pfn 无效直接失败。 */
static int read_physical_address(u64 pa, void __user *buf, size_t size)
{
    void *mapped;
    size_t left;
    int ok;

    if (!pfn_valid(pa >> 12))
        return 0;

    mapped = ioremap_cache(pa, size);
    if (!mapped)
        return 0;

    __check_object_size(mapped, size, true);
    left = copy_to_user(buf, mapped, size);
    ok = (left == 0);
    iounmap(mapped);
    return ok;
}

/* ================================================================== */
/* 6. 物理内存写  [.text 0x0300, 212 字节]                             */
/* ================================================================== */
/* 部分写入失败时把剩余用户缓冲清零，避免脏数据。 */
static int write_physical_address(u64 pa, const void __user *buf, size_t size)
{
    void *mapped;
    size_t left;
    int ok;

    if (!pfn_valid(pa >> 12))
        return 0;

    mapped = ioremap_cache(pa, size);
    if (!mapped)
        return 0;

    __check_object_size(mapped, size, false);
    left = copy_from_user(mapped, buf, size);
    ok = (left == 0);
    if (left)
        memset(mapped + (size - left), 0, left);
    iounmap(mapped);
    return ok;
}

/* ================================================================== */
/* 7. 进程内存读  [.text 0x03d4, 184 字节]                             */
/* ================================================================== */
/* 手工走页表拿物理地址，再 read_physical_address。不经过 access_process_vm，
 * 因此不受 ptrace 限制、不需要目标进程权限。 */
static int read_process_memory(u64 va, void __user *buf, size_t size)
{
    u64 pa = translate_linear_address(my_mm, va);
    if (!pa)
        return 0;
    return read_physical_address(pa, buf, size);
}

/* ================================================================== */
/* 8. 进程内存写  [.text 0x048c, 184 字节]                             */
/* ================================================================== */
static int write_process_memory(u64 va, const void __user *buf, size_t size)
{
    u64 pa = translate_linear_address(my_mm, va);
    if (!pa)
        return 0;
    return write_physical_address(pa, buf, size);
}

/* ================================================================== */
/* 9. 模块基址  [.text 0x0544, 220 字节]                               */
/* ================================================================== */
/*
 * 遍历 mm->mmap（偏移 0），vm_next 偏移 0x10，vm_file 偏移 0xa0，
 * file_path() 取路径后 strrchr('/') 取 basename，与用户给的名字 strcmp。
 * 命中返回 vma->vm_start（vm_start 在偏移 0）。
 */
static unsigned long get_module_base(pid_t pid, const char *module_name)
{
    struct pid *p;
    struct task_struct *task;
    struct mm_struct *mm;
    struct vm_area_struct *vma;
    char path[0xff];
    char *base_name;
    unsigned long ret = -1;

    p = find_get_pid(pid);
    if (!p)
        return -1;
    task = get_pid_task(p, PIDTYPE_PID);
    if (!task)
        return -1;
    mm = get_task_mm(task);
    if (!mm)
        return -1;
    mmput(mm);

    for (vma = mm->mmap; vma; vma = vma->vm_next)
    {
        if (!vma->vm_file)
            continue;
        if (!vma->vm_file->f_path.dentry)
            continue;
        file_path(vma->vm_file, path, sizeof(path));
        base_name = strrchr(path, '/');
        base_name = base_name ? base_name + 1 : path;
        if (!strcmp(base_name, module_name))
        {
            ret = vma->vm_start;
            break;
        }
    }
    return ret;
}

/* ================================================================== */
/* 10. 触摸注入  [.text 0x0c3c, 1092 字节]                             */
/* ================================================================== */
/*
 * 10 个 MT slot，每个 slot 状态在 input_dev->mt 数组里，步长 0x40，
 * 空闲 slot 的标志位为 bit31（-1）。
 * 按下: ABS_MT_SLOT → input_mt_report_slot_state(1) → BTN_TOUCH=1
 *       → ABS_MT_POSITION_X/Y → ABS_MT_PRESSURE=30 → ABS_MT_TOUCH_MAJOR=30
 *       → SYN_REPORT
 * 抬起: ABS_MT_SLOT → BTN_TOUCH=0 → input_mt_report_slot_state(0)
 *       → ABS_MT_TRACKING_ID=-1 → SYN_REPORT
 */
static int Touch(int action, int x, int y)
{
    struct input_dev *idev = touch_dev;
    int slot = -1;
    int i;

    if (!idev)
        return 0;

    mutex_lock(&touch_mutex);

    /* 找一个空闲 slot */
    for (i = 0; i < 10; i++)
    {
        if (!(*(int *)((char *)idev->mt + 0x44 + i * 0x40) & 0x80000000))
            continue;
        slot = i;
        break;
    }
    if (slot < 0)
    {
        mutex_unlock(&touch_mutex);
        return 1;
    }
    current_slot = slot;

    mutex_lock(&mb);
    current_touchx = x;
    current_touchy = y;

    input_event(idev, EV_ABS, ABS_MT_SLOT, slot);
    if (action)
    {
        isdown = 1;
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
        isdown = 0;
        input_event(idev, EV_KEY, BTN_TOUCH, 0);
        input_mt_report_slot_state(idev, MT_TOOL_FINGER, false);
        input_event(idev, EV_ABS, ABS_MT_TRACKING_ID, -1);
        input_event(idev, EV_SYN, SYN_REPORT, 0);
    }
    mutex_unlock(&mb);
    mutex_unlock(&touch_mutex);
    return 1;
}

/* ================================================================== */
/* 11. read() —— 激活  [.text 0x1080, 188 字节]                        */
/* ================================================================== */
/*
 * 共享页 ware 布局:
 *   ware[0x00] = 0        未激活标志
 *   ware[0x01] = 驱动回写 0x11 成功 / 0x10 失败
 *   ware[0x02] = "1"      校验串（vrfy）
 *   ware[0x0c] = pid      目标进程
 * 成功后: my_mm = 目标 mm，vertical = 1。
 */
static ssize_t ox_read(struct file *file, char __user *buf, size_t count,
                       loff_t *ppos)
{
    if (ware[0])
        return 0;

    if (strcmp(vrfy, (char *)ware + 2))
    {
        ware[1] = 0x10;
        return 0;
    }

    if (!gettaskmm(*(int *)(ware + 0x0c)))
    {
        ware[1] = 0x10;
        return 0;
    }

    vertical = 1;
    ware[1] = 0x11;
    return 0;
}

/* ================================================================== */
/* 12. mmap() —— 共享页重映射  [.text 0x113c, 140 字节]                */
/* ================================================================== */
/*
 * 把 init 时 kmalloc 的那一页（ware）映射给用户。
 * ware 是内核线性映射地址，先转物理:
 *   if (ware & (1UL << 38))  phys = ware - kimage_voffset;
 *   else                     phys = (ware & 0x3fffffffff) + memstart_addr;
 * 再 remap_pfn_range(vma, vma->vm_start, phys>>12, vm_end-vm_start, prot)
 */
static int reshare(struct file *file, struct vm_area_struct *vma)
{
    unsigned long phys;
    unsigned long vsize = vma->vm_end - vma->vm_start;
    int ret;

    if ((unsigned long)ware & (1UL << 38))
        phys = (unsigned long)ware - kimage_voffset;
    else
        phys = ((unsigned long)ware & 0x3fffffffffUL) + memstart_addr;

    ret = remap_pfn_range(vma, vma->vm_start, phys >> PAGE_SHIFT, vsize,
                          vma->vm_page_prot);
    return ret ? -EAGAIN : 0;
}

/* ================================================================== */
/* 13. perf 断点回调 —— fd 下发  [.text 0x11c8, 400 字节]               */
/* ================================================================== */
/*
 * 驱动 init 时在 do_vfs_ioctl 上挂了 HW_BREAKPOINT_X（每个 CPU 一个）。
 * 任何进程执行 ioctl(fd, cmd, 0x666) 时命中，此时 pt_regs:
 *   regs[2] (偏移 0x10) = ioctl 的 arg = 0x666
 *   regs[3] (偏移 0x18) = 用户缓冲区指针
 * 回调里 anon_inode_getfd("...", &my_fops, NULL, O_RDWR) 造 fd 写回用户。
 */
static void perf_event_handler(struct perf_event *ev,
                               struct perf_sample_data *data,
                               struct pt_regs *regs)
{
    struct pt_regs *r = regs;
    char req[0x14];
    int fd;

    if (tg == 1)
    {
        perf_event_disable(ev);
        perf_event_release_kernel(ev);
    }

    if (r->regs[2] != 0x666)
        return;
    if (!access_ok(VERIFY_WRITE, (void __user *)r->regs[3], sizeof(req)))
        return;
    if (copy_from_user(req, (void __user *)r->regs[3], sizeof(req)))
        return;

    fd = anon_inode_getfd("ox", &my_fops, NULL, O_RDWR);
    filedescription = fd;
    if (fd < 0)
        return;

    *(int *)req = fd;
    if (copy_to_user((void __user *)r->regs[3], req, sizeof(req)))
        return;

    tg = 1;
    perf_event_disable(ev);
    perf_event_release_kernel(ev);
}

/* ================================================================== */
/* 14. ioctl 分发  [.text 0x0620, 1564 字节]                           */
/* ================================================================== */
static long dispatch_ioctl(struct file *file, unsigned int cmd,
                           unsigned long arg)
{
    if (vertical != 1)
        return -1;

    switch (cmd)
    {
    case 0x801: /* 读内存 */
    {
        OX_MEM_REQ req;
        if (msg != 1)
            return -1;
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -1;
        if (!read_process_memory(req.addr, (void __user *)req.buf, req.size))
            return -1;
        return 0;
    }

    case 0x802: /* 写内存 */
    {
        OX_MEM_REQ req;
        if (msg != 1)
            return -1;
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -1;
        if (!write_process_memory(req.addr, (void __user *)req.buf, req.size))
            return -1;
        return 0;
    }

    case 0x803: /* 模块基址 */
    {
        OX_MODULE_REQ req;
        if (msg != 1)
            return -1;
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -1;
        if (copy_from_user(name, (void __user *)req.name, 0x31))
            return -1;
        req.base = get_module_base(req.pid, name);
        if (copy_to_user((void __user *)arg, &req, sizeof(req)))
            return -1;
        return 0;
    }

    case 0x4900: /* 绑定 input 设备 */
    {
        struct list_head *node;
        struct input_dev *idev;

        if (msg != 1)
            return -1;
        if (copy_from_user(tc, (void __user *)arg, sizeof(tc)))
            return -1;

        node = input_dev_list->next;
        pos = node;
        if (node == input_dev_list)
            return -1;

        while (1)
        {
            /* input_dev 在 input_dev_list 里的成员偏移 0x528 */
            idev = container_of(node, struct input_dev, node);
            dev = idev;
            if (!strncmp(idev->name, tc, strlen(tc)))
            {
                touch_dev = idev;
                break;
            }
            node = node->next;
            pos = node;
            if (node == input_dev_list)
                return -1;
        }
        return 0;
    }

    case 0x5400: /* 触摸注入 */
    {
        int action, x, y;
        if (msg != 1)
            return -1;
        if (copy_from_user(tc, (void __user *)arg, sizeof(tc)))
            return -1;

        /* LEGACY (4.x/5.4): {u8 action; u32 x; u32 y;} packed
         * MODERN (5.10+)  : {u32 x; u32 y; u8 action;} */
#if OX_TOUCH_LAYOUT == 1
        x = *(u32 *)(tc + 0);
        y = *(u32 *)(tc + 4);
        action = *(u8 *)(tc + 8);
#else
        action = *(u8 *)(tc + 0);
        x = *(u32 *)(tc + 1);
        y = *(u32 *)(tc + 5);
#endif
        if (!Touch(action, x, y))
            return -1;
        return 0;
    }

    case 0x4500: /* 解绑触摸设备 */
        if (msg != 1)
            return -1;
        touch_dev = NULL;
        return 0;

    case 0x6b00: /* 释放共享页 */
    {
        unsigned long page = (unsigned long)ware;
        if (msg != 1)
            return -1;
        msg = 1;
        /* ClearPageReserved(page) */
        clear_bit(PG_reserved, &virt_to_page((void *)page)->flags);
        kfree(ware);
        ware = NULL;
        return 0;
    }

    default:
        return -1;
    }
}

/* ================================================================== */
/* 15. 模块初始化  [.init.text 0x0000, 836 字节]                       */
/* ================================================================== */
/*
 * 步骤:
 *  1) kaddr_lookup_name(0) → kallsyms_lookup_name 地址
 *  2) kallsyms_lookup_name("do_vfs_ioctl")      → addr
 *  3) kallsyms_lookup_name("input_dev_list")    → input_dev_list
 *  4) 构造 perf_event_attr（PERF_TYPE_BREAKPOINT, bp_addr=do_vfs_ioctl,
 *     bp_len=4, bp_type=HW_BREAKPOINT_X），对 8 个 CPU 各建一个
 *  5) kmalloc 一页 → ware，SetPageReserved
 *  6) 把本模块从 __this_module 链表摘掉（隐藏模块）
 */
static int __init entry_init(void)
{
    struct perf_event_attr attr;
    int cpu, i;
    unsigned long page;

    my_kallsyms_lookup_name = (void *)kaddr_lookup_name("kallsyms_lookup_name");
    addr = my_kallsyms_lookup_name("do_vfs_ioctl");
    input_dev_list = (void *)my_kallsyms_lookup_name("input_dev_list");

    if (!input_dev_list)
    {
        printk("\0013Failed to locate input_dev_list.\n");
        return -1;
    }
    if (addr == (unsigned long)-1)
        return -6;

    memset(&attr, 0, sizeof(attr));
    attr.type = PERF_TYPE_BREAKPOINT;
    attr.size = sizeof(attr);
    attr.sample_period = 1;
    attr.bp_type = HW_BREAKPOINT_X;
    attr.bp_addr = addr;
    attr.bp_len = sizeof(long);
    attr.disabled = 0;
    attr.exclude_kernel = 0;
    attr.exclude_hv = 0;

    for (i = 0; i < 8; i++)
    {
        event = perf_event_create_kernel_counter(&attr, i, NULL,
                                                 perf_event_handler);
        if (IS_ERR(event))
            continue;
        perf_event_enable(event);
        msleep(100);
        if (tg)
            break;
    }

    page = (unsigned long)kmalloc(0x1000, GFP_KERNEL);
    ware = (u8 *)page;
    SetPageReserved(virt_to_page((void *)page));

    /* 隐藏模块: kobject_del + 从 module 链表摘除 */
    kobject_del(&THIS_MODULE->mkobj.kobj);
    list_del(&THIS_MODULE->list);
    kfree(THIS_MODULE->sect_attrs);
    THIS_MODULE->sect_attrs = NULL;
    THIS_MODULE->notes_attrs = NULL;

    return 0;
}

static void __exit entry_exit(void)
{
    /* 空实现：驱动不支持卸载 */
}

module_init(entry_init);
module_exit(entry_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("XiYue");
MODULE_DESCRIPTION("XiYue");
MODULE_INFO(vermagic, "4.14.117-perf SMP preempt mod_unload modversions aarch64");

/* ================================================================== */
/* 附: 各版本差异                                                      */
/* ================================================================== */
/*
 * [1] 触摸结构布局
 *     4.9 / 4.14 / 4.19 / 5.4 的 0x5400 分支:
 *         ldrb w0,[tc]; ldur w1,[tc,#1]; ldur w2,[tc,#5]
 *         → {u8 action; u32 x; u32 y;} packed
 *     5.10 / 5.15 / 6.1:
 *         ldp w21,w20,[tc]; ldrb w22,[tc,#8]
 *         → {u32 x; u32 y; u8 action;}
 *     用 -DOX_TOUCH_LAYOUT=1 切换。
 *
 * [2] input_dev 链表成员偏移
 *     4.14: 0x528，4.19: 0x5d0，5.10: 0x208（见各版本 dispatch 里的 sub）
 *
 * [3] 页表层级
 *     4.14/4.19/5.4 为 3 级（pgd/pmd/pte），5.10+ 为 4 级
 *     （多一次 pud 遍历，translate 里多一层 ubfx #0x15,#9）。
 *
 * [4] 6.1 版本加了 CFI（.rela.text.__cfi_check）与 PAC（paciasp/autiasp），
 *     Touch 逻辑被内联进 dispatch_ioctl，且 0x4900/0x5400 分支被拆散。
 *
 * [5] 所有 25 个变体的命令字、结构尺寸（0x28/0x18/0x2c）完全一致。
 */
