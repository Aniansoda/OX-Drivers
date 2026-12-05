#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 ko 的 vermagic 字符串改写成目标内核的值。

用途：0CRC 路线下 __versions 已清空，符号 CRC 不再校验，但内核
      check_modinfo() -> same_magic() 仍然严格比对 vermagic。
      跨小版本复用模块时（例如 6.6.66 编的装到 6.6.118），
      把 vermagic 改成目标设备的值即可通过这一关。

做法：.modinfo 段是 SHT_PROGBITS，内核只按 sh_offset/sh_size 读取。
      新字符串更长时无法原地覆盖，所以整段重建后追加到文件末尾，
      再更新该段的 sh_offset/sh_size。段表本身在文件尾部，
      追加数据会落在段表之后，不影响 ELF 结构。
"""

import struct
import sys

SHT_NOBITS = 8


def sections(d):
    if d[:4] != b'\x7fELF':
        raise SystemExit('不是 ELF')
    if d[4] != 2:
        raise SystemExit('只支持 ELF64')
    shoff = struct.unpack_from('<Q', d, 0x28)[0]
    es = struct.unpack_from('<H', d, 0x3A)[0]
    n = struct.unpack_from('<H', d, 0x3C)[0]
    si = struct.unpack_from('<H', d, 0x3E)[0]
    if es < 64 or n == 0:
        raise SystemExit('段表异常')
    so = struct.unpack_from('<Q', d, shoff + si * es + 24)[0]
    ss = struct.unpack_from('<Q', d, shoff + si * es + 32)[0]
    nm = bytes(d[so:so + ss])
    out = []
    for k in range(n):
        h = shoff + k * es
        no = struct.unpack_from('<I', d, h)[0]
        end = nm.find(b'\0', no)
        name = nm[no:end if end >= 0 else None].decode('latin1')
        out.append({
            'hdr': h,
            'name': name,
            'type': struct.unpack_from('<I', d, h + 4)[0],
            'off': struct.unpack_from('<Q', d, h + 24)[0],
            'size': struct.unpack_from('<Q', d, h + 32)[0],
        })
    return out


def read_vermagic(d, secs):
    for s in secs:
        if s['name'] != '.modinfo' or s['type'] == SHT_NOBITS:
            continue
        blob = bytes(d[s['off']:s['off'] + s['size']])
        for item in blob.split(b'\0'):
            if item.startswith(b'vermagic='):
                return item[9:].decode('latin1')
    return ''


def main(argv):
    if len(argv) < 3:
        print('用法: patch_vermagic.py <ko> <新vermagic> [-n|--dry-run]')
        print('例: patch_vermagic.py ox.ko "6.6.118-android15-8-gXXXX-ab123-4k SMP preempt mod_unload modversions aarch64"')
        return 2

    path = argv[1]
    target = argv[2].strip()
    # 允许只给版本段（同 Wind 的 release），尾部从原 vermagic 继承
    if ' ' not in target:
        pass
    dry = '-n' in argv or '--dry-run' in argv

    d = bytearray(open(path, 'rb').read())
    secs = sections(d)

    cur = read_vermagic(d, secs)
    print('原 vermagic: %s' % (cur or '(无)'))

    # 与 Wind 的 fix_vermagic 一致：target 若不含空格，则只替换版本段，
    # 尾部（SMP preempt mod_unload modversions aarch64）沿用原值。
    if ' ' not in target and cur and ' ' in cur:
        suffix = cur.split(' ', 1)[1]
        target = target + ' ' + suffix
        print('仅替换版本段，尾部沿用: %s' % target)
    print('新 vermagic: %s' % target)

    if not target:
        return 2

    modinfo = None
    for s in secs:
        if s['name'] == '.modinfo':
            modinfo = s
            break
    if modinfo is None:
        raise SystemExit('.modinfo 段不存在')

    blob = bytes(d[modinfo['off']:modinfo['off'] + modinfo['size']])
    items = [x for x in blob.split(b'\0') if x]

    replaced = False
    new_items = []
    for it in items:
        if it.startswith(b'vermagic='):
            new_items.append(b'vermagic=' + target.encode('latin1'))
            replaced = True
        else:
            new_items.append(it)
    if not replaced:
        new_items.append(b'vermagic=' + target.encode('latin1'))

    new_blob = b'\0'.join(new_items) + b'\0'
    pad = (8 - len(new_blob) % 8) % 8
    new_blob += b'\0' * pad

    print('modinfo 段: %d -> %d 字节 (%+d)' %
          (modinfo['size'], len(new_blob), len(new_blob) - modinfo['size']))

    if dry:
        print('dry-run, 未写文件')
        return 0

    new_off = len(d)
    d += new_blob
    struct.pack_into('<Q', d, modinfo['hdr'] + 24, new_off)
    struct.pack_into('<Q', d, modinfo['hdr'] + 32, len(new_blob))

    open(path, 'wb').write(bytes(d))

    # 复核
    chk = bytearray(open(path, 'rb').read())
    got = read_vermagic(chk, sections(chk))
    ok = got == target
    print('写出 %s (%d 字节)' % (path, len(chk)))
    print('复核: %s' % ('OK' if ok else '失败 -> %s' % got))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))