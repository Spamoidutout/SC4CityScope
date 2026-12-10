import pefile, capstone, struct, sys, re
import os
pe=pefile.PE(os.environ.get('SC4_EXE', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'exe', 'sc4.exe')), fast_load=True)
img=pe.get_memory_mapped_image()
B=0x400000
md=capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
def u32(va): return struct.unpack_from('<I',img,va-B)[0]
def f32(va): return struct.unpack_from('<f',img,va-B)[0]
def cstr(va):
    try:
        s=img[va-B:va-B+80].split(b'\0')[0]
        if len(s)>=3 and all(32<=c<127 for c in s): return s.decode()
    except Exception: pass
    return None
def annotate(ins):
    notes=[]
    for m in re.finditer(r'0x([0-9a-f]{6,8})',ins.op_str):
        v=int(m.group(1),16)
        if 0x680000<=v<0x7BF000:
            s=cstr(v)
            if s: notes.append('"%s"'%s)
            else:
                try:
                    fv=f32(v); 
                    if abs(fv)<1e7 and fv!=0: notes.append('f32=%g'%fv)
                    notes.append('[%08x]'%u32(v))
                except Exception: pass
    if ins.mnemonic=='push' and ins.op_str.startswith('0x'):
        v=int(ins.op_str,16)
        if 0x30000000<=v<0x50000000: notes.append('f=%g'%struct.unpack('<f',struct.pack('<I',v))[0])
    return '  ; '+' '.join(notes) if notes else ''
def dis(start,end=None,maxn=2000):
    code=img[start-B:(end or start+0x3000)-B]
    n=0
    for ins in md.disasm(code,start):
        print('%08x: %-28s %s %s%s'%(ins.address,ins.bytes.hex(),ins.mnemonic,ins.op_str,annotate(ins)))
        n+=1
        if end is None and ins.mnemonic=='ret' and n>5: break
        if n>=maxn: break
if __name__=='__main__':
    s=int(sys.argv[1],16); e=int(sys.argv[2],16) if len(sys.argv)>2 and sys.argv[2]!='-' else None
    dis(s,e, int(sys.argv[3]) if len(sys.argv)>3 else 2000)
