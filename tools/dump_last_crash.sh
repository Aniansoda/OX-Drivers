#!/system/bin/sh
#
# dump_last_crash.sh —— 抓取上一次重启（panic/oops）的内核日志
#
# 用法（Shizuku / adb shell / root 都行）：
#   sh dump_last_crash.sh              # 抓取并打印关键段
#   sh dump_last_crash.sh /sdcard/x.txt  # 指定输出文件
#
# Shizuku:
#   adb shell sh /sdcard/Android/data/moe.shizuku.privileged.api/start.sh
#   adb shell rish -c "sh /sdcard/dump_last_crash.sh"
#

OUT="${1:-/sdcard/ox_crash_$(date +%Y%m%d_%H%M%S).txt}"

say() { echo "$*" | tee -a "$OUT"; }

: > "$OUT" 2>/dev/null || OUT="/data/local/tmp/ox_crash.txt"
: > "$OUT"

# ---------- 权限探测 ----------
ROOT=0
if command -v su >/dev/null 2>&1; then
    su -c id 2>/dev/null | grep -q "uid=0" && ROOT=1
fi

rd() {
    # rd <path>  读文件，自动尝试 root
    if [ "$ROOT" = "1" ]; then
        su -c "cat '$1'" 2>/dev/null
    else
        cat "$1" 2>/dev/null
    fi
}

lsd() {
    if [ "$ROOT" = "1" ]; then
        su -c "ls -l '$1'" 2>/dev/null
    else
        ls -l "$1" 2>/dev/null
    fi
}

say "=========================================================="
say " OX 驱动崩溃日志抓取"
say " 时间      : $(date)"
say " root      : $ROOT"
say " 内核      : $(uname -r)"
say " 机型      : $(getprop ro.product.model 2>/dev/null)"
say " 系统      : $(getprop ro.build.version.release 2>/dev/null) / $(getprop ro.build.display.id 2>/dev/null)"
say " 输出文件  : $OUT"
say "=========================================================="

# ---------- 1. pstore（最可靠，ramoops 保留上次 panic） ----------
say ""
say "---------- [1] /sys/fs/pstore ----------"
lsd /sys/fs/pstore 2>/dev/null || say "  (无 pstore 目录)"

PSTORE_HIT=0
for f in /sys/fs/pstore/console-ramoops-0 /sys/fs/pstore/console-ramoops \
         /sys/fs/pstore/dmesg-ramoops-0 /sys/fs/pstore/console-ramoops.enc.z; do
    [ -e "$f" ] || continue
    say "  -> 命中 $f ($(lsd "$f" | awk '{print $5}') 字节)"
    rd "$f" > "${OUT}.pstore" 2>/dev/null
    if [ -s "${OUT}.pstore" ]; then
        PSTORE_HIT=1
        say "  -> 已保存到 ${OUT}.pstore"
    fi
done

# ---------- 2. /proc/last_kmsg（4.x 常见） ----------
if [ "$PSTORE_HIT" = "0" ] && [ -e /proc/last_kmsg ]; then
    say ""
    say "---------- [2] /proc/last_kmsg ----------"
    rd /proc/last_kmsg > "${OUT}.pstore" 2>/dev/null
    if [ -s "${OUT}.pstore" ]; then
        PSTORE_HIT=1
        say "  -> 已保存到 ${OUT}.pstore"
    else
        say "  -> 读取失败（shell 权限不足，需要 root）"
    fi
fi

# ---------- 3. dropbox（系统层记录） ----------
say ""
say "---------- [3] /data/system/dropbox ----------"
for f in $(lsd /data/system/dropbox 2>/dev/null | grep -iE "SYSTEM_LAST_KMSG|SYSTEM_TOMBSTONE|SYSTEM_RESTART" | awk '{print $NF}' | tail -3); do
    say "  -> 命中 $f"
    rd "/data/system/dropbox/$f" >> "${OUT}.pstore" 2>/dev/null
done

# ---------- 4. 本次启动的 dmesg（看模块加载状态） ----------
say ""
say "---------- [4] 本次启动 dmesg（模块相关） ----------"
rd /proc/kmsg >/dev/null 2>&1 || true
dmesg 2>/dev/null | grep -iE "ox:|entryi|XiYue|perf_event|breakpoint|Oops|panic" | tail -40 | tee -a "$OUT"

# ---------- 5. 已加载模块 ----------
say ""
say "---------- [5] 模块状态 ----------"
(lsmod 2>/dev/null | grep -iE "ox|entryi|XiYue") || say "  lsmod 里没有 ox/entryi（驱动自隐藏生效或未加载）"
say "  /dev 下有 ox 节点吗: $(ls /dev 2>/dev/null | grep -i ox || echo 无)"

# ---------- 6. 关键段提取 ----------
if [ -s "${OUT}.pstore" ]; then
    say ""
    say "=========================================================="
    say " 上次崩溃关键段"
    say "=========================================================="
    grep -nE "Unable to handle kernel|Internal error: Oops|Kernel panic|BUG:|kernel BUG|PC is at|lr :|Call trace|pc :|Watchdog|watchdog|hard LOCKUP|soft lockup|SError|synchronous external abort" \
        "${OUT}.pstore" | tail -60 | tee -a "$OUT"
    say ""
    say "---------- Call trace 原文 ----------"
    awk '/Call trace|Call Trace/{f=1} f{print; if(++n>35) exit}' "${OUT}.pstore" | tee -a "$OUT"
    say ""
    say "---------- 崩溃前 60 行 ----------"
    tail -60 "${OUT}.pstore" | tee -a "$OUT"
else
    say ""
    say "!! 没抓到上次崩溃日志"
    say "   可能原因："
    say "   1) ramoops/pstore 未启用（/proc/cmdline 里没有 ramoops）"
    say "   2) 日志被清空（dmesg -C 或重启多次覆盖）"
    say "   3) shell 权限不足，需要 root 再跑一次"
    say ""
    say "   /proc/cmdline:"
    rd /proc/cmdline 2>/dev/null | tee -a "$OUT"
fi

say ""
say "=========================================================="
say " 完整文件: $OUT"
say " pstore 副本: ${OUT}.pstore"
say " 把这两个文件拉出来："
say "   adb pull $OUT"
say "   adb pull ${OUT}.pstore"
say "=========================================================="