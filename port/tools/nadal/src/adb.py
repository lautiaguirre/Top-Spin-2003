import sys,struct,collections
sys.path.insert(0,'port/tools/federer')
from pak import Pak
def load(p='game/Media/Wads/GamePart.wad'):
    return Pak(open(p,'rb'),0)
class Adb:
    def __init__(s,data):
        s.d=data; W=lambda o:struct.unpack_from('<I',data,o)[0]; T=lambda o,n:data[o:o+n].split(b'\0')[0].decode('latin1')
        nc,nv,nr,nf=W(0x18),W(0x1C),W(0x28),W(0x24); s.rs=W(0x2C); o=0x34; s.cats=[]
        for _ in range(nc): s.cats.append((T(o+4,32),W(o+36),W(o+40))); o+=44
        s.vals=[]
        for _ in range(nv): s.vals.append(T(o+4,36)); o+=40
        s.f=collections.OrderedDict()
        for _ in range(nf): s.f[T(o,32)]=(W(o+32),W(o+36),W(o+40)); o+=44
        s.base=o; s.n=nr
    def raw(s,k,name): t,o,z=s.f[name]; b=s.base+k*s.rs+o; return s.d[b:b+z]
if __name__=='__main__':
    P=load(); 
    ext=collections.Counter(e[0].rsplit('.',1)[-1].lower() for e in P.entries); print(ext)
    for e in P.entries:
        if e[0].lower().endswith('.adb'): print(e[:3],P.tab[e[1]])
    a=Adb(P.data(P.find('Player.adb')[1])); print(a.n,a.rs)
    for c,n,f in a.cats: print(c,a.vals[f:f+n])
    print(a.f)
