import sys,os,site
sys.path.append(site.getusersitepackages()); sys.path.insert(0,'port/tools/federer')
S=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
from pak import Pak
import preview,struct,zlib
from ooo import *
from convert import read_fig,crc
for w in sys.argv[1:]:
    b=os.path.basename(w)[:-4]; o='%s/x/%s'%(S,b); os.makedirs(o,exist_ok=True)
    p=Pak(open(w,'rb'),0)
    print(b,[(e[0],e[1],p.tab[e[1]][0] if e[1]<p.cnt else None) for e in p.entries])
    for e in p.entries:
        if e[1]<p.cnt:
            d=p.data(e[1])
            if d: open(o+'/'+e[0],'wb').write(d)
    f=read_ooo(open(o+'/PlayerLod00.ooo','rb').read())
    for q in f['objs']: print('  %02x'%q['kind'],q['mesh']['name'],sum(c for _,c,_ in q['vb']),len(q['mesh']['strip']),[hex(t[0]) for t in q['mesh']['tex']],len(q.get('7e',[])))
    preview.main(o+'/PlayerLod00.ooo',o+'/Tex.pak',o+'/prev.png',crop=True)
    print(open(o+'/Player.ini').read())
