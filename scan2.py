import glob,os
from elftools.elf.elffile import ELFFile
from capstone import *
for p in sorted(glob.glob('ko/*.ko')):
    e=ELFFile(open(p,'rb')); st=e.get_section_by_name('.symtab')
    fn=[s for s in st.iter_symbols() if s.name=='dispatch_ioctl'][0]
    code=e.get_section_by_name('.text').data(); off=fn['st_value']
    md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
    vals=[]
    for ins in md.disasm(code[off:off+fn['st_size']],off):
        if ins.mnemonic=='mov' and ins.op_str.startswith('w8, #0x'):
            vals.append(ins.op_str.split('#')[1])
    print(os.path.basename(p), fn['st_size'], vals)
