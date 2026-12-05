#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 ox.ko 打包成 OX 原版风格的 .sh 刷入脚本，并按内核版本命名输出 zip。"""

import os
import sys
import zipfile

HEADER = '# 定义ANSI转义码\nESC_SEQ="\\x1b["\nRESET_SEQ="${ESC_SEQ}0m"\nCOLOR_SEQ="${ESC_SEQ}38;5;"\n\n# 定义颜色代码\nCOLOR_RED="${COLOR_SEQ}9m"\nCOLOR_GREEN="${COLOR_SEQ}10m"\nCOLOR_YELLOW="${COLOR_SEQ}11m"\nCOLOR_BLUE="${COLOR_SEQ}12m"\n\n\necho -e "${COLOR_YELLOW}→ 下方出现 Invalid argument 再试一次${RESET_SEQ}"\necho -e "${COLOR_YELLOW}→ OPPO Realme 一加 需要过签名验证 + 升级到安卓13${RESET_SEQ}"\necho\necho -e "${COLOR_YELLOW}→ 需要先开辅助再执行该驱动安装脚本${RESET_SEQ}"\n#echo\n#[root@localhost ~]# cat test.sh\n#!/bin/sh\n#rm -rf /data/koyz\n\necho 0>/data/nh\necho -n 0>/data/nh2\necho -n 0>/data/nh3\necho -n 0>/data/nh4\necho -n 0>/data/nh5\n#echo -e "${COLOR_YELLOW}正在检测是否已经刷入过一次 ...${RESET_SEQ}"\necho\nsleep 1.6\ntc=0\nif [[ ! -e /data/nh ]]; then\necho -e "${COLOR_RED}无需重复刷入！每次开机刷一次就行，如需升级驱动请先重启。${RESET_SEQ}"\ntc=1\nfi\nif [[ ! -e /data/nh2 ]]; then\necho -e "${COLOR_RED}无需重复刷入！每次开机刷一次就行，如需升级驱动请先重启。${RESET_SEQ}"\ntc=1\nfi\nif [[ ! -e /data/nh3 ]]; then\necho -e "${COLOR_RED}无需重复刷入！每次开机刷一次就行，如需升级驱动请先重启。${RESET_SEQ}"\ntc=1\nfi\nif [[ ! -e /data/nh4 ]]; then\necho -e "${COLOR_RED}无需重复刷入！每次开机刷一次就行，如需升级驱动请先重启。${RESET_SEQ}"\ntc=1\nfi\nif [[ ! -e /data/nh5 ]]; then\necho -e "${COLOR_RED}无需重复刷入！每次开机刷一次就行，如需升级驱动请先重启。${RESET_SEQ}"\ntc=1\nfi\n\nrm -rf /data/nh\nrm -rf /data/nh2\nrm -rf /data/nh3\nrm -rf /data/nh4\nrm -rf /data/nh5\n\nif [ "$tc" -eq 1 ]; then\n    exit\nfi\n\n\nprog_name="/data/temp"\nname=$(tr -dc \'a-z\' < /dev/urandom | head -c 6)\nwhile echo "$name" | grep -q "\'"\ndo\nname=$(tr -dc \'a-z\' < /dev/urandom | head -c 6)\ndone\n\nsed "1,/^# END OF THE SCRIPT/d" "$0" > ${prog_name}   # 导出二进制程序，这个步骤很重要 ...\nchmod u+x ${prog_name}\n\nkopath="/data/temp"\nxxd -p  ${kopath} | tr -d \'\\n\' | tr -d \' \' >${kopath}2\nsed -i "s/00656e7472796900/0077616e62616900/g" ${kopath}2\nxxd -p -r ${kopath}2>${kopath}\nrm -rf ${kopath}2\n#上面是entryi替换为wanbai\nsed -i "s/wanbai/$name/g" /data/temp\n\n# 复刻 Wind 的 fix_vermagic：把 vermagic 版本段改成当前内核 release，尾部保留\nFVM_B64="__FVM_B64__"\nif [ -n "$FVM_B64" ]; then\n    echo "$FVM_B64" | base64 -d > /data/.oxfvm 2>/dev/null\n    if [ -s /data/.oxfvm ]; then\n        chmod 755 /data/.oxfvm\n        /data/.oxfvm ${prog_name}\n    fi\n    rm -f /data/.oxfvm\nfi\n\necho -e "${COLOR_RED}正在刷入... (1分钟之内完成，如死机请长按电源键10秒强制重启)${RESET_SEQ}"\n\ninsmod ${prog_name}\nrm -f ${prog_name}\necho\necho -e "${COLOR_GREEN}执行命令结束！${RESET_SEQ}"\n#echo -e "${COLOR_GREEN}请耐心等待辅助识别，一般需要3~60秒。${RESET_SEQ}"\n#echo\n#echo -e "${COLOR_YELLOW}等待过程出现卡死属于正常现象，如超过60秒还未识别到驱动，请长按电源键强制重启手机后再试一次。${RESET_SEQ}"\n\nrm -rf /data/koyz\nrm -rf /data/temp\n\n\n# WARNING: Do not modify the following !!!\nexit 0\n\n# END OF THE SCRIPT\n'


def read_vermagic(ko_path):
    import struct
    d = open(ko_path, 'rb').read()
    if d[:4] != b'\x7fELF':
        return ''
    shoff = struct.unpack_from('<Q', d, 0x28)[0]
    es = struct.unpack_from('<H', d, 0x3A)[0]
    n = struct.unpack_from('<H', d, 0x3C)[0]
    si = struct.unpack_from('<H', d, 0x3E)[0]
    so = struct.unpack_from('<Q', d, shoff + si * es + 24)[0]
    ss = struct.unpack_from('<Q', d, shoff + si * es + 32)[0]
    nm = d[so:so + ss]
    for k in range(n):
        o = shoff + k * es
        no = struct.unpack_from('<I', d, o)[0]
        name = nm[no:nm.index(b'\0', no)].decode('latin1')
        if name == '.modinfo':
            off = struct.unpack_from('<Q', d, o + 24)[0]
            size = struct.unpack_from('<Q', d, o + 32)[0]
            for x in d[off:off + size].split(b'\0'):
                if x.startswith(b'vermagic='):
                    return x[9:].decode('latin1')
    return ''


def build_sh(ko_path, kver, fvm_b64=''):
    body = open(ko_path, 'rb').read()
    head = HEADER.replace('__FVM_B64__', fvm_b64).encode()
    # 自检: sed 依赖行首标记, 缺失会删掉整个脚本
    if b'\n# END OF THE SCRIPT\n' not in head:
        raise SystemExit('::error::脚本缺少行首 "# END OF THE SCRIPT" 标记')
    if head.rfind(b'\n# END OF THE SCRIPT\n') + len(b'\n# END OF THE SCRIPT\n') != len(head):
        raise SystemExit('::error::标记行不在脚本末尾')
    return head + body


def main(argv):
    if len(argv) < 2:
        print('用法: mksh.py <目录|ko...> [-o 输出目录]')
        return 2

    outdir = 'dist'
    if '-o' in argv:
        outdir = argv[argv.index('-o') + 1]

    fvm_b64 = ''
    if '--fvm' in argv:
        import base64 as _b64
        fp = argv[argv.index('--fvm') + 1]
        fvm_b64 = _b64.b64encode(open(fp, 'rb').read()).decode()
        print('嵌入 fixvermagic: %s (%d -> base64 %d)' %
              (fp, os.path.getsize(fp), len(fvm_b64)))

    skip = {'-o', outdir, '--fvm'}
    if '--fvm' in argv:
        skip.add(argv[argv.index('--fvm') + 1])
    args = [a for a in argv[1:] if a not in skip]
    kos = []
    for a in args:
        if os.path.isdir(a):
            for f in sorted(os.listdir(a)):
                if f.endswith('.ko'):
                    kos.append(os.path.join(a, f))
        elif a.endswith('.ko'):
            kos.append(a)

    if not kos:
        print('没找到 .ko')
        return 1

    os.makedirs(outdir, exist_ok=True)
    made = []

    for ko in kos:
        base = os.path.basename(ko)
        kver = base[len('ox-'):-len('.ko')] if base.startswith('ox-') else base[:-3]
        sh = os.path.join(outdir, 'ox-%s.sh' % kver)
        data = build_sh(ko, kver, fvm_b64)
        open(sh, 'wb').write(data)
        os.chmod(sh, 0o755)
        made.append(sh)
        print('%-24s %8d 字节 -> %s' % (kver, len(data), sh))

    zip_path = os.path.join(outdir, 'ox-drivers-sh.zip')
    with zipfile.ZipFile(zip_path, 'w', zipfile.ZIP_DEFLATED) as z:
        for sh in made:
            z.write(sh, os.path.basename(sh))
    print('打包: %s (%d 个脚本, %d 字节)' %
          (zip_path, len(made), os.path.getsize(zip_path)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
