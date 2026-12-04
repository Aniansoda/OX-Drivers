# OX 驱动源码（模块化重构，支持 4.9 ~ 6.18）

按 Wind_drivers 的组织方式，把逆向出来的 OX / entryi 驱动拆成单功能文件，
附 Kconfig 与 Makefile，可直接放进内核树编译。

## 文件划分

| 文件 | 对应原 .text | 功能 |
|---|---|---|
| `entry.c` | `.init.text` 0x0000 / `.exit.text` | 模块入口、全局变量、`file_operations`、init/exit |
| `sym.c` `sym.h` | 0x0000 (252B) | `kaddr_lookup_name` 暴力定位 + 三个符号解析 |
| `memory.c` `memory.h` | 0x0178 / 0x0248 / 0x0300 / 0x03d4 / 0x048c | 三级页表遍历、物理读写、进程内存读写 |
| `process.c` `process.h` | 0x0200 / 0x0544 | `gettaskmm`、`get_module_base` |
| `touch.c` `touch.h` | 0x0c3c (1092B) | MT 多点触控注入、input_dev 绑定 |
| `perf.c` `perf.h` | 0x11c8 (400B) | `do_vfs_ioctl` 断点、`anon_inode_getfd` 下发 fd |
| `sharemem.c` `sharemem.h` | 0x1080 / 0x113c | 共享页分配、mmap、read 激活握手 |
| `hide.c` `hide.h` | `.init.text` 0x0194~0x0254 | 模块自隐藏（摘链表 + 摘 sysfs） |
| `ioctl.c` `ioctl.h` | 0x0620 (1564B) | 7 条命令分发 |
| `util.c` `util.h` | 0x00fc (124B) | `generate_random_int` |
| `comm.h` | — | 命令字、请求结构、全局 extern |
| `compat.h` | — | 4.9~6.1 版本兼容层 |
| `Kconfig` / `Makefile` | — | 构建 |

## 模块总览

```
ox_init
 ├─ ox_sym_init          kallsyms_lookup_name / do_vfs_ioctl / input_dev_list
 ├─ ox_perf_install      do_vfs_ioctl 上挂 8 个 HW_BREAKPOINT_X
 ├─ ox_shared_alloc      kmalloc 0x1000 + SetPageReserved
 └─ ox_hide_module       kobject_del + list_del
```

用户态拿 fd 的路径：

```
任意进程 ioctl(anyfd, anycmd, 0x666), x3=&req
        │
        ▼
do_vfs_ioctl 断点命中 → ox_perf_handler
        ├─ regs->regs[2] == 0x666 ?
        ├─ copy_from_user(req, regs->regs[3], 0x14)
        ├─ anon_inode_getfd("ox", &ox_fops, NULL, O_RDWR)
        └─ copy_to_user(regs->regs[3], &req, 0x14)
        │
        ▼
用户 mmap(fd, 0x1000) → ox_shared_mmap → remap_pfn_range
用户写共享页 [0]=0, [2]="1", [0xc]=pid
用户 read(fd)        → ox_shared_read → ox_bind_pid, vertical=1, [1]=0x11
        │
        ▼
ioctl 0x801 / 0x802 / 0x803 / 0x4900 / 0x5400 / 0x4500 / 0x6b00
```

## 命令表

| 命令 | 名称 | 结构 | 大小 |
|---|---|---|---|
| `0x801` | `OX_OP_READ_MEM` | `OX_MEM_REQ` | 0x28 |
| `0x802` | `OX_OP_WRITE_MEM` | `OX_MEM_REQ` | 0x28 |
| `0x803` | `OX_OP_MODULE_BASE` | `OX_MODULE_REQ` + 0x31 名字 | 0x18 |
| `0x4900` | `OX_OP_TOUCH_BIND` | `OX_TOUCH_BIND` | 0x2c |
| `0x5400` | `OX_OP_TOUCH_INJECT` | `OX_TOUCH_REQ` | 0x2c |
| `0x4500` | `OX_OP_TOUCH_UNBIND` | — | — |
| `0x6b00` | `OX_OP_RELEASE` | — | — |

## GitHub Actions 自动构建

[`.github/workflows/build-ox.yml`](../.github/workflows/build-ox.yml) 覆盖：

- OX 原始版本：4.9.186 / 4.14.117 / 4.14.180 / 4.14.186 / 4.19.81 /
  4.19.113 / 4.19.157 / 4.19.191 / 5.4.61 / 5.4.86 / 5.4.147 / 5.4.210 /
  5.4.233 / 5.10 / 5.10.1 / 5.15 / 6.1
- 新增版本：6.6 / 6.7 / 6.8 / 6.9 / 6.10 / 6.11 / 6.12 / 6.13 / 6.14 /
  6.15 / 6.16 / 6.17 / 6.18

工作流分三个阶段：`matrix` 生成版本列表 → `build` 并行编译（`max-parallel: 8`）
→ `collect` 汇总成 `ox-driver-all-kernels.tar.gz`。支持手动触发并只编单个版本。

本地复现单个版本：

```sh
./scripts/build_kernel.sh 6.12
```

## 编译

独立编译（推荐，在目标内核树根目录）：

```sh
make M=/path/to/driver ARCH=arm64 \
     CROSS_COMPILE=aarch64-linux-gnu- \
     CC=clang LD=ld.lld \
     modules
```

产出 `ox.ko`。

指定触摸布局（不指定则按内核版本自动选）：

```sh
make M=/path/to/driver ARCH=arm64 OX_TOUCH_LAYOUT=1 modules
```

内置进内核树：

```sh
cp -r driver <kernel>/drivers/ox
echo 'source "drivers/ox/Kconfig"' >> <kernel>/drivers/Kconfig
echo 'obj-$(CONFIG_OX_DRIVER) += ox/' >> <kernel>/drivers/Makefile
```

## 版本兼容（compat.h）

| 项 | 4.9 ~ 5.4 | 5.10 ~ 6.1 | 6.6 ~ 6.18 |
|---|---|---|---|
| `OX_PAGE_OFFSET` | `0xffffffc000000000` | `0xffffff8000000000` | 同 5.10 |
| `OX_PTE_ADDR_MASK` | `0x3ffffff000` | `0x7ffffff000` | 同 5.10（52 位 PA 另算） |
| 触摸布局 | `{u8;u32;u32}` | `{u32;u32;u8}` | 同 5.10 |
| VMA 遍历 | `mm->mmap` 链表 | `mm->mmap` 链表 | `VMA_ITERATOR` + `for_each_vma` |
| `perf_event_create_kernel_counter` | 4 参 | 4 参 | **5 参**（多 context） |
| `anon_inode_getfd` | 有 | 有 | **6.12 起移除** → `anon_inode_getfile` + `fd_install` |
| `memstart_addr` | 链接解析 | 链接解析 | **运行时 kallsyms 解析** |
| `ClearPageReserved` | `clear_bit(...)` | `ClearPageReserved()` | 同 5.10 |
| `access_ok` | 三参 | 两参 | 两参 |

页表遍历逻辑在所有版本里都是三级索引（pgd → pmd → pte），只是地址空间参数不同。

### 6.6 ~ 6.18 具体改动

| 文件 | 改动 |
|---|---|
| `compat.h` | 新增 `OX_HAVE_VMA_ITER`、`OX_PERF_CREATE`、`OX_USE_ANON_GETFILE`、`OX_PA_BITS_52`、`OX_MEMSTART` / `OX_KIMAGE_VOFFSET` |
| `process.c` | 6.1+ 用 `vma_iter_init` + `for_each_vma`；`file_path` 解析不到时回退 `dentry->d_name.name`；基址减去 `vm_pgoff << PAGE_SHIFT` |
| `perf.c` | `OX_PERF_CREATE` 适配 5 参；`ox_make_fd()` 在 6.12+ 走 `anon_inode_getfile` + `get_unused_fd_flags` + `fd_install` |
| `sym.c` | 运行时解析 `memstart_addr` / `kimage_voffset`，不再依赖链接期导出 |
| `memory.c` | 52 位 PA 时按 `(pte & 0x300) << 42` 拼高位 |
| `hide.c` | 6.6+ 不再动 `sect_attrs`（结构体已精简） |

### 为什么 `memstart_addr` 要改成运行时解析

4.x ~ 5.x 的 GKI 导出这两个符号，模块直接引用即可。6.6 起部分厂商配置
不再 `EXPORT_SYMBOL`，链接期会报 undefined。改成 init 时用
`kallsyms_lookup_name` 拿地址再解引用，全版本通吃，代价是页表遍历前
必须保证 `ox_sym_init()` 成功（entry.c 里已经是这个顺序）。

## 与原 .ko 的对应

原驱动每个内核版本编一份，25 个变体。本目录用宏收敛差异，一份源码覆盖。
关键逻辑逐行对应，函数头注释里标了原 `.text` 偏移，方便和
[out_414117.txt](../out_414117.txt) 的反汇编对拍。

## 自检清单

1. `insmod ox.ko` 后 `dmesg` 无报错（只有 `Failed to locate input_dev_list.` 才说明符号没找到）
2. `lsmod | grep ox` 为空 → 自隐藏生效
3. 用户态 `ox_open_self()` 返回 ≥ 0 → perf 断点通道通
4. `ox_attach()` 后共享页 `[1] == 0x11` → 激活成功
5. `ox_module_base("libUE4.so")` 返回非 `-1` → 模块基址走得通
6. 触摸先用 LEGACY 布局，坐标不对换 MODERN
