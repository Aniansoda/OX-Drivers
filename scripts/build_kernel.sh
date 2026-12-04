#!/usr/bin/env bash
#
# build_kernel.sh —— 单版本内核模块构建脚本
#
# 用法:
#   ./build_kernel.sh <内核版本> [输出目录]
#
# 示例:
#   ./build_kernel.sh 4.14.117
#   ./build_kernel.sh 6.6
#   ./build_kernel.sh 6.18 /tmp/out
#
# 流程:
#   1. 下载 kernel.org 官方 tarball（失败回退 git clone）
#   2. arm64 defconfig + modules_prepare
#   3. 把 driver/ 拷进 drivers/ox
#   4. make M=drivers/ox modules
#   5. 把 ox.ko 拷到输出目录，文件名带版本号
#

set -euo pipefail

KVER="${1:?用法: $0 <内核版本> [输出目录]}"
OUTDIR="${2:-$(pwd)/out}"
JOBS="${JOBS:-$(nproc)}"
ARCH=arm64
CROSS="${CROSS_COMPILE:-aarch64-linux-gnu-}"
CC_BIN="${CC:-}"
MAKE_EXTRA="${MAKE_EXTRA:-}"
LOCALVER="${LOCALVERSION_STR:-}"
FULL_BUILD="${FULL_BUILD:-0}"

# 版本 -> 主版本号（4.9 -> 4.9, 6.18 -> 6.18）
KMAJOR="$(echo "$KVER" | cut -d. -f1-2)"
KX="$(echo "$KVER" | cut -d. -f1)"

WORK="/tmp/ox-build/${KVER}"
SRC="${WORK}/linux-${KVER}"
DRV_SRC="$(cd "$(dirname "$0")/../driver" && pwd)"

mkdir -p "$OUTDIR" "$WORK"

if [ -n "$MAKE_EXTRA" ]; then
	CC_ARG="$MAKE_EXTRA"
elif [ -n "$CC_BIN" ]; then
	CC_ARG="CC=$CC_BIN"
else
	CC_ARG="CC=${CROSS}gcc"
fi

echo "==> 构建 ox.ko for linux-${KVER}  (${CC_ARG})"

# ---------- 1. 取内核源码 ----------
if [ ! -d "$SRC" ]; then
	cd "$WORK"
	URL="https://cdn.kernel.org/pub/linux/kernel/v${KX}.x/linux-${KVER}.tar.xz"
	echo "==> 下载 ${URL}"
	if curl -fsSL --retry 3 -o "linux-${KVER}.tar.xz" "$URL"; then
		tar -xf "linux-${KVER}.tar.xz"
	else
		echo "==> tarball 不存在，回退 git clone tag v${KVER}"
		git clone --depth 1 --branch "v${KVER}" \
			"https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git" \
			"$SRC"
	fi
fi

cd "$SRC"

# ---------- 2. 配置 ----------
make ARCH=$ARCH CROSS_COMPILE=$CROSS defconfig >/dev/null

# 模块必需项；MODVERSIONS 关掉，避免符号 CRC 对不上
scripts/config --file .config \
	-e MODULES \
	-e MODULE_UNLOAD \
	-d MODVERSIONS \
	-d MODULE_SIG \
	-d MODULE_SIG_ALL \
	-e DEBUG_INFO_NONE 2>/dev/null || true

# 对齐设备 vermagic：必须 SMP + PREEMPT + MODVERSIONS
scripts/config --file .config \
	-e SMP \
	-e PREEMPT \
	-d PREEMPT_VOLUNTARY \
	-d PREEMPT_NONE \
	-e MODVERSIONS 2>/dev/null || true

if [ -n "$LOCALVER" ]; then
	scripts/config --file .config --set-str LOCALVERSION "$LOCALVER"
	scripts/config --file .config -d LOCALVERSION_AUTO
fi

# 6.x 的 CFI 会让模块加载失败，构建期先关掉
if [ "$KX" -ge 6 ] 2>/dev/null; then
	scripts/config --file .config -d CFI_CLANG -d CFI 2>/dev/null || true
fi

# 老内核用新 GCC 会因 -Werror 挂掉
make ARCH=$ARCH CROSS_COMPILE=$CROSS olddefconfig >/dev/null

echo "==> modules_prepare"
if ! make -j"$JOBS" ARCH=$ARCH CROSS_COMPILE=$CROSS HOSTCFLAGS="-fcommon -w" $CC_ARG \
	modules_prepare > /tmp/prepare-${KVER}.log 2>&1; then
	echo "!! modules_prepare 失败，尾部日志:"
	tail -40 /tmp/prepare-${KVER}.log
	exit 1
fi

# modules_prepare 不生成 Module.symvers，modpost 会告警；
# 这里补一个空的避免构建中断
[ -f Module.symvers ] || : > Module.symvers
# ---------- 2.5 完整内核构建（拿真实 vmlinux.symvers） ----------
if [ "$FULL_BUILD" = "1" ]; then
	echo "==> 完整构建内核（arm64 ${KCONFIG_TARGET:-defconfig}），生成真实 CRC"
	if ! make -j"$JOBS" ARCH=$ARCH CROSS_COMPILE=$CROSS HOSTCFLAGS="-fcommon -w" \
		$CC_ARG KCFLAGS="-Wno-error -fcommon" modules \
		> /tmp/full-${KVER}.log 2>&1; then
		echo "!! 完整构建失败，尾部日志:"
		tail -40 /tmp/full-${KVER}.log
		exit 1
	fi
	if [ -s vmlinux.symvers ]; then
		cp vmlinux.symvers Module.symvers
		echo "==> 使用 vmlinux.symvers ($(wc -l < Module.symvers) 条符号)"
	elif [ -s Module.symvers ]; then
		echo "==> 使用 Module.symvers ($(wc -l < Module.symvers) 条符号)"
	else
		echo "!! 完整构建后仍无 symvers"
		exit 1
	fi
fi


# ---------- 3. 放进内核树 ----------
rm -rf drivers/ox
cp -r "$DRV_SRC" drivers/ox

grep -q "drivers/ox/Kconfig" drivers/Kconfig || \
	echo 'source "drivers/ox/Kconfig"' >> drivers/Kconfig
grep -q "drivers/ox/" drivers/Makefile || \
	echo 'obj-$(CONFIG_OX_DRIVER) += ox/' >> drivers/Makefile

scripts/config --file .config -e OX_DRIVER
make ARCH=$ARCH CROSS_COMPILE=$CROSS olddefconfig >/dev/null

# ---------- 4. 构建模块 ----------
MODPOST_WARN=""
[ "$FULL_BUILD" = "1" ] || MODPOST_WARN="KBUILD_MODPOST_WARN=1"
echo "==> 构建模块"
if ! make -j"$JOBS" ARCH=$ARCH CROSS_COMPILE=$CROSS HOSTCFLAGS="-fcommon -w" $CC_ARG \
	$MODPOST_WARN M=drivers/ox KCFLAGS="-Wno-error -fcommon" modules \
	> /tmp/build-${KVER}.log 2>&1; then
	echo "!! 构建失败: linux-${KVER}，尾部日志:"
	tail -60 /tmp/build-${KVER}.log
	exit 1
fi

# ---------- 5. 收集产物 ----------
KO="drivers/ox/ox.ko"
if [ ! -f "$KO" ]; then
	echo "!! 未生成 ox.ko"
	exit 1
fi

DEST="${OUTDIR}/ox-${KVER}.ko"
cp "$KO" "$DEST"
echo "==> 产物: $DEST"
file "$DEST" 2>/dev/null || true
