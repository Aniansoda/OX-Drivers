#
# OX driver Makefile
#
# 用法（在对应内核树根目录）:
#   make M=/path/to/driver ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
#
# 只编单个版本时可覆盖:
#   make M=... OX_TOUCH_LAYOUT=1 modules
#

ccflags-y += -Os -fno-unwind-tables -fno-asynchronous-unwind-tables
ccflags-y += -fno-stack-protector

ifdef OX_TOUCH_LAYOUT
ccflags-y += -DOX_TOUCH_LAYOUT=$(OX_TOUCH_LAYOUT)
endif

obj-m += entryi.o
obj-m += oxdiag.o
oxdiag-y := diag.o
entryi-y := entry.o sym.o memory.o process.o touch.o perf.o kprobe.o sharemem.o uring.o hide.o ioctl.o util.o
