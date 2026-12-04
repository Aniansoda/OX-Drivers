import sys
from elftools.elf.elffile import ELFFile
from capstone import *
p=sys.argv[1]
e=ELFFile(open(p,'rb')); st=e.get_section_by_name('.symtab')
fn=[s for s in st.iter_symbols() if s.name=='dispatch_ioctl'][0]
code=e.get_section_by_name('.text').data(); off=fn['st_value']
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
ins=list(md.disasm(code[off:off+fn['st_size']],off))
# find 0x5400 branch target
tgt=None
for i,x in enumerate(ins):
    if x.mnemonic=='mov' and x.op_str=='w8, #0x5400':
        for y in ins[i:i+6]:
            if y.mnemonic=='b.eq': tgt=int(y.op_str.split('#')[1],16)
print('target',hex(tgt) if tgt else None)
if tgt:
    for x in ins:
        if x.address>=tgt and x.address<tgt+0x60:
            print('%04x %-8s %s'%(x.address,x.mnemonic,x.op_str))
