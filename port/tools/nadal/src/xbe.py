import struct,sys
X=open('game/TopSpin(Game).xbe','rb').read(); base,=struct.unpack_from('<I',X,0x104); ns,sh=struct.unpack_from('<II',X,0x11C)
secs=[]
for k in range(ns):
    o=sh-base+56*k; fl,va,vs,ra,rs,nm=struct.unpack_from('<6I',X,o); secs.append((X[nm-base:X.index(b'\0',nm-base)].decode(),va,vs,ra,rs))
def f2v(o):
    for n,va,vs,ra,rs in secs:
        if ra<=o<ra+rs: return va+o-ra
def v2f(v):
    for n,va,vs,ra,rs in secs:
        if va<=v<va+rs: return ra+v-va
try:
    from capstone import *
    md=Cs(CS_ARCH_X86,CS_MODE_32); md.skipdata=True
except ImportError: pass
def dis(v,n=200,stop=True):
    o=v2f(v); c=0
    for i in md.disasm(X[o:o+n*8],v):
        print(hex(i.address),i.mnemonic,i.op_str); c+=1
        if c>=n or (stop and i.mnemonic=='int3'): break
def refs(v):
    p=struct.pack('<I',v); o=X.find(p); r=[]
    while o>=0: r.append(f2v(o)); o=X.find(p,o+1)
    return [hex(x) for x in r if x]
