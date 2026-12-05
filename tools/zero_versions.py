#!/usr/bin/env python3
# -*- coding: utf-8 -*-

import os
import struct
import sys

TARGET_EXACT = ('__versions',)
TARGET_SUFFIX = ('version_ext_crcs', 'version_ext_names')

SHT_STRTAB = 3


def is_target(name):
    if name in TARGET_EXACT:
        return True
    return any(name.endswith(sfx) for sfx in TARGET_SUFFIX)


def sections(d):
    if d[:4] != b'\x7fELF':
        raise SystemExit('不是 ELF 文件')
    if d[4] != 2:
        raise SystemExit('只支持 ELF64 (EI_CLASS=%d)' % d[4])
    shoff = struct.unpack_from('<Q', d, 0x28)[0]
    shentsize = struct.unpack_from('<H', d, 0x3A)[0]
    shnum = struct.unpack_from('<H', d, 0x3C)[0]
    shstrndx = struct.unpack_from('<H', d, 0x3E)[0]
    if shentsize < 64 or shnum == 0:
        raise SystemExit('ELF 头异常: shentsize=%d shnum=%d' % (shentsize, shnum))
    base = shoff + shstrndx * shentsize
    stroff = struct.unpack_from('<Q', d, base + 24)[0]
    strsize = struct.unpack_from('<Q', d, base + 32)[0]
    strtab = d[stroff:stroff + strsize]
    out = []
    for i in range(shnum):
        hdr = shoff + i * shentsize
        nameoff = struct.unpack_from('<I', d, hdr)[0]
        end = strtab.find(b'\0', nameoff)
        name = strtab[nameoff:end if end >= 0 else None].decode('latin1')
        size = struct.unpack_from('<Q', d, hdr + 32)[0]
        sh_type = struct.unpack_from('<I', d, hdr + 4)[0]
        sh_flags = struct.unpack_from('<Q', d, hdr + 8)[0]
        out.append({'idx': i, 'name': name, 'hdr': hdr, 'size': size,
                    'type': sh_type, 'flags': sh_flags})
    return out


def main(argv):
    if len(argv) < 2 or argv[1] in ('-h', '--help'):
        print(__doc__)
        return 0

    src = argv[1]
    out = src
    dry = False
    i = 2
    while i < len(argv):
        a = argv[i]
        if a in ('-n', '--dry-run'):
            dry = True
            i += 1
        elif a == '-o':
            if i + 1 >= len(argv):
                sys.stderr.write('-o 后面要跟路径\n')
                return 2
            out = argv[i + 1]
            i += 2
        else:
            sys.stderr.write('未知参数: %s\n' % a)
            return 2

    data = bytearray(open(src, 'rb').read())
    secs = sections(data)
    hit = [s for s in secs if is_target(s['name'])]
    if not hit:
        sys.stderr.write('没有 __versions 段: 这种 ko 只能 insmod -f, 不是零 CRC 路线的对象\n')
        return 1
    if not any(s['name'] == '__versions' for s in hit):
        sys.stderr.write('有扩展版本段但没有 __versions: same_magic 会退化, 不合路线要求\n')
        return 1

    print('%-24s %-10s %s' % ('段', '原长度', '处理后'))
    for s in hit:
        print('%-24s %-10d %s' % (s['name'], s['size'],
                                  '0 (dry-run)' if dry else '0'))
    if dry:
        print('dry-run, 未写文件')
        return 0

    if out == src:
        bak = src + '.bak'
        if not os.path.exists(bak):
            open(bak, 'wb').write(bytes(data))
            print('原文件已备份: %s' % bak)
    changed = 0
    for s in hit:
        # 关键：不能只把 sh_size 设 0。
        # 内核查版本时先 find_sec("__versions")，它只看 SHF_ALLOC 和名字，
        # 段还在就会返回索引；接着 num_versions = sh_size/4 = 0，
        # 循环一次都不跑，check_version 直接 return 0 -> -EINVAL。
        # 所以要同时去掉 SHF_ALLOC 并把类型改成 SHT_NULL，
        # 让 find_sec 直接跳过 -> versindex=0 -> try_to_force_load()。
        struct.pack_into('<Q', data, s['hdr'] + 32, 0)   # sh_size = 0
        if s['flags'] & 0x2:
            struct.pack_into('<Q', data, s['hdr'] + 8, s['flags'] & ~0x2)
        struct.pack_into('<I', data, s['hdr'] + 4, 0)    # sh_type = SHT_NULL
        changed += 1
    if out == src:
        with open(out, 'r+b') as f:
            f.seek(0)
            f.write(data)
    else:
        open(out, 'wb').write(bytes(data))

    chk = sections(bytearray(open(out, 'rb').read()))
    vers = {s['name']: s['size'] for s in chk if is_target(s['name'])}
    ok = all(v == 0 for v in vers.values())
    print('写出 %s (%d 字节)  改动 %d 段  段长度复核: %s'
          % (out, os.path.getsize(out), changed, 'OK' if ok else '失败'))
    print('version 类段: %s' % vers)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
