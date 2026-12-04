import sys
from elftools.elf.elffile import ELFFile
from capstone import *
from capstone.arm64 import *
p=sys.argv[1]; secname=sys.argv[2] if len(sys.argv)>2 else '.text'
e=ELFFile(open(p,'rb'))
symtab=e.get_section_by_name('.symtab')
syms={}
for i,s in enumerate(symtab.iter_symbols()):
    if s.name: syms[i]=s.name
sec=e.get_section_by_name(secname)
code=sec.data(); base=sec['sh_addr']
rel={}
for rn in ['.rela'+secname]:
    rs=e.get_section_by_name(rn)
    if rs:
        for r in rs.iter_relocations():
            rel[r['r_offset']]=(syms.get(r['r_info_sym'],'?'),r['r_info_type'])
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM); md.detail=True
lines=[]
for ins in md.disasm(code,base):
    note=''
    if ins.address in rel:
        note='  ; '+rel[ins.address][0]+' (t%d)'%rel[ins.address][1]
    lines.append('0x%04x: %-8s %-30s%s'%(ins.address,ins.mnemonic,ins.op_str,note))
print('\n'.join(lines))
