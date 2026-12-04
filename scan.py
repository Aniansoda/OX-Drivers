import glob,os,sys
from elftools.elf.elffile import ELFFile
from capstone import *
for p in sorted(glob.glob('ko/*.ko')):
    e=ELFFile(open(p,'rb'))
    st=e.get_section_by_name('.symtab')
    fn=None
    for s in st.iter_symbols():
        if s.name=='dispatch_ioctl': fn=s
    if not fn: print(p,'no dispatch'); continue
    sec=e.get_section_by_name('.text'); code=sec.data()
    off=fn['st_value']; size=fn['st_size']
    md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
    cmds=[]
    for ins in md.disasm(code[off:off+size],off):
        if ins.mnemonic=='cmp' and ins.op_str.startswith('w1, #'):
            v=int(ins.op_str.split('#')[1],16) if 'x' in ins.op_str.split('#')[1] else int(ins.op_str.split('#')[1])
            cmds.append(hex(v))
    print(os.path.basename(p), fn['st_size'], ' '.join(cmds))
