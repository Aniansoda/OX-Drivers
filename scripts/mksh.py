#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 ox.ko 打包成 OX 原版风格的 .sh 刷入脚本，并按内核版本命名输出 zip。"""

import os
import sys
import zipfile

HEADER = '''#!/system/bin/sh
ESC_SEQ="\\x1b["
RESET_SEQ="${ESC_SEQ}0m"
COLOR_SEQ="${ESC_SEQ}38;5;"
COLOR_RED="${COLOR_SEQ}9m"
COLOR_GREEN="${COLOR_SEQ}10m"
COLOR_YELLOW="${COLOR_SEQ}11m"

TARGET_KVER="__KVER__"
TARGET_MM=$(echo "${TARGET_KVER}" | cut -d. -f1-2)
CUR_KVER=$(uname -r)
CUR_MM=$(echo "${CUR_KVER}" | cut -d. -f1-2)

echo -e "${COLOR_YELLOW}→ 脚本内核: ${TARGET_KVER}${RESET_SEQ}"
echo -e "${COLOR_YELLOW}→ 当前内核: ${CUR_KVER}${RESET_SEQ}"

if [ "${CUR_MM}" != "${TARGET_MM}" ]; then
    echo -e "${COLOR_RED}内核版本不匹配(需要 ${TARGET_MM}.x)，已中止。${RESET_SEQ}"
    exit 1
fi

if [ "$(id -u)" != "0" ]; then
    echo -e "${COLOR_RED}需要 root 权限执行${RESET_SEQ}"
    exit 1
fi

prog_name="/data/temp_$$"
sed "1,/^# END OF THE SCRIPT/d" "$0" > "${prog_name}" || exit 1
chmod 755 "${prog_name}"

echo -e "${COLOR_RED}正在刷入...${RESET_SEQ}"
insmod "${prog_name}"
r=$?
rm -f "${prog_name}"

if [ $r -eq 0 ]; then
    echo -e "${COLOR_GREEN}驱动刷入成功！${RESET_SEQ}"
else
    echo -e "${COLOR_RED}刷入失败($r)，请重启后再试，或换其他版本脚本。${RESET_SEQ}"
fi

exit $r

# END OF THE SCRIPT
'''


def build_sh(ko_path, kver):
    body = open(ko_path, 'rb').read()
    head = HEADER.replace('__KVER__', kver).encode()
    return head + body


def main(argv):
    if len(argv) < 2:
        print('用法: mksh.py <目录|ko...> [-o 输出目录]')
        return 2

    outdir = 'dist'
    if '-o' in argv:
        outdir = argv[argv.index('-o') + 1]

    args = [a for a in argv[1:] if a != '-o' and a != outdir]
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
        data = build_sh(ko, kver)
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
