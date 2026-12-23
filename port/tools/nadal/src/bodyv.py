import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
import body
from body import *
m=build(True); P,B,W,F,pr=m['P'],m['B'],m['W'],m['F'],m['prt']; print(len(P),len(F),{p:int((pr==p).sum()) for p in range(9)})
np.savez(S+'/body.npz',**{k:m[k] for k in('P','B','W','F','prt','arm')},names=np.array(m['names']))
from anim import *; import struct
d=open(S+'/Player.art','rb').read(); nm,par,A,pos=parse(d); NM=[x.decode('latin1') for x in nm]; idm=struct.unpack_from('<1083i',d,len(d)-4332)
def figb():
    f=open(S+'/Men.fig','rb').read(); n=struct.unpack_from('<I',f,4)[0]; st=8+n*44; o={}
    for k in range(n):
        r=struct.unpack_from('<10fI',f,8+44*k); q=np.array(r[6:10]); q/=np.linalg.norm(q); o[f[st+r[10]:].split(b'\0')[0].decode('latin1')]=(qm(q),np.array(r[:3]))
    return o
FB=figb()
def pose_(B,G,P0):
    o=np.zeros_like(B)
    for k,b in enumerate(m['names']):
        i=NM.index(b) if b in NM else NM.index('B_jambe_D' if 'D' in b[-1] else 'B_jambe_G'); R,t=FB[b]; o+=W[:,k:k+1]*((B-t)@R@G[i].T+P0[i])
    return o
col=np.array([(214,140,100),(214,140,100),(70,160,60),(225,225,225),(225,225,225),(180,180,180),(180,180,180),(120,85,70),(250,190,150)],float)
def vw(X,j,yaw,h=78,H=330,W_=300):
    Q=X[F].reshape(-1,3); return view(Q,np.arange(len(Q)).reshape(-1,3),yaw,H,W_,c=j,h=h,vcol=np.repeat(col[pr],3,0),front=-1,ss=2)[:,::-1]
rows=[]
for i,q in((852,1.),(846,1.),(1050,1.),(419,.62),(370,.5)):
    a=A[idm[i]]; G,P0=fk(a,par); k=int(q*(a.nf-1)); X=pose_(B,G[k],P0[k]); rows.append(np.concatenate([vw(X,P0[k][5],y) for y in(0,1.0,2.1,3.14,4.2,5.3)],1))
Image.fromarray(np.concatenate(rows,0)).save(S+'/b.png')
