# OX-Drivers

OX / entryi (XiYue) Android 内核驱动源码，按功能拆分，支持 4.9 ~ 6.18。

## 目录

```
driver/    内核模块源码（Kconfig + Makefile）
tools/     0CRC 工具（zero_versions.py）
scripts/   本地构建与 .sh 打包脚本
.github/   GitHub Actions 工作流
```

## 命令表

| 命令 | 功能 | 结构大小 |
|---|---|---|
| 0x801 | 读目标进程内存 | 0x28 |
| 0x802 | 写目标进程内存 | 0x28 |
| 0x803 | 取模块基址 | 0x18 |
| 0x4900 | 绑定 input_dev | 0x2c |
| 0x5400 | 触摸注入 | 0x2c |
| 0x4500 | 解绑触摸设备 | - |
| 0x6b00 | 释放共享页 | - |

## 支持内核

- 原有：4.9.186 / 4.14.117 / 4.14.180 / 4.14.186 / 4.19.81 / 4.19.113 / 4.19.157 / 4.19.191 / 5.4.61 / 5.4.86 / 5.4.147 / 5.4.210 / 5.4.233
- AOSP r00：5.10.198 / 5.15.149 / 6.1 / 6.6.66 / 6.12.58 / 6.18.21

## 编译

CI 使用 AOSP kernel/common 的 r00 分支 + LLVM，构建方式与 Wind 驱动一致：

- 5.10 / 5.15：LLVM 14，full 模式
- 6.1：LLVM 17
- 6.6：LLVM 18
- 6.12：LLVM 19
- 6.18：LLVM 21
- 6.x 走 modpost 拿 `vmlinux.symvers`

编完执行 0CRC：`tools/zero_versions.py` 把 `__versions` 段长度清零，
vermagic 尾巴保留 `SMP preempt mod_unload modversions aarch64`。

本地单版本：

```sh
./scripts/build_kernel.sh 6.12
```

## 刷入

产物为 `.sh`，格式与 OX 原版一致：脚本头 + `# END OF THE SCRIPT` + 原始 ko 二进制。

```sh
su -c "sh ox-6.6.66.sh"
```

脚本用 `sed` 从自身尾部抠出 ko 到 `/data/temp_$$`，`insmod` 后删除。
