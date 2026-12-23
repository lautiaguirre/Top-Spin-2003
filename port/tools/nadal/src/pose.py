# poses of any model: python pose.py S out.png <ooo> <texpak> [name filter regex to hide]
import sys,re; S=sys.argv[1]; sys.path[:0]=[S+'/work']
import check as CK
OUT,OOO,TEX=sys.argv[2:5]; HIDE=re.compile(sys.argv[5]) if len(sys.argv)>5 else None
import ooo as OO
_r=CK.read_ooo
def rd(b):
    o=_r(b)
    if HIDE: o['objs']=[q for q in o['objs'] if not HIDE.search(q['mesh']['name'].decode('latin1'))]
    return o
_l=CK.loadm
def lm(a,b):
    CK.read_ooo=rd; r=_l(OOO,TEX); CK.read_ooo=_r; return r
CK.loadm=lm
from play import *
V0=[(852,1.),(846,1.),(1050,1.),(169,.3)]
def sheet(ps=V0,yaws=(0,1.0,2.1,3.14,4.2,5.3),joint=5,h=80,H=330,W_=300):
    rows=[]
    for i,q in ps:
        a=A[idm[i]]; G,P=fk(a,par); f=int(q*(a.nf-1)); v,n=skin(G[f],P[f])
        rows.append(np.concatenate([view(v,Fc,y,H,W_,c=P[f][joint],h=h,uv=UV,tex=TX,N=n,front=-1,ss=2)[:,::-1] for y in yaws],1))
    return np.concatenate(rows,0)
if __name__=='__main__': Image.fromarray(sheet()).save(OUT)
