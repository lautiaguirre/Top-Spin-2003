from check import *          # loadm, view, fig...
from anim import *
import struct
d=open(S+'/Player.art','rb').read(); names,par,A,pos=parse(d); NM=[n.decode('latin1') for n in names]
idm=[struct.unpack_from('<i',d,len(d)-4*1083+4*k)[0] for k in range(1083)]
def figb():
    f=open(S+'/Men.fig','rb').read(); n=struct.unpack_from('<I',f,4)[0]; st=8+n*44; o={}
    for k in range(n):
        r=struct.unpack_from('<10fI',f,8+44*k); nm=f[st+r[10]:].split(b'\0')[0].decode('latin1'); q=np.array(r[6:10]); q/=np.linalg.norm(q); o[nm]=(qm(q),np.array(r[:3]))
    return o
FB=figb()
V,Nn,UV,Fc,I,big=loadm(S+'/out/PlayerLod01.ooo',S+'/out/Tex.pak')
# hand/finger/face bones ride on the wrist/head
def owner(b):
    if b in NM: return NM.index(b)
    return NM.index('B_poignet_D') if b.endswith('_D') and FB[b][1][0]<-60 else NM.index('B_poignet_G') if b.endswith('_G') and FB[b][1][0]>60 else NM.index('B_tête')
TX=big.copy(); TX[...,3]=255
bones=sorted({b for i in I for b,_ in i}); OW=np.array([owner(b) for b in bones]); W=np.zeros((len(V),26),np.float32)
bi={b:k for k,b in enumerate(bones)}
for k,i in enumerate(I):
    for b,w in i: W[k,OW[bi[b]]]+=w
BR=np.array([FB[n][0] for n in NM]); BP=np.array([FB[n][1] for n in NM])
Vl=np.einsum('bji,vbj->vbi',BR,V[:,None]-BP[None]); Nl=np.einsum('bji,vj->vbi',BR,Nn)
def skin(G,P):
    X=np.einsum('bij,vbj->vbi',G,Vl)+P[None]; v=(X*W[...,None]).sum(1); n=(np.einsum('bij,vbj->vbi',G,Nl)*W[...,None]).sum(1); return v.astype(np.float32),n
def frame(G,P,yaw=0,H=230,W_=200,h=235,c=(0,95,0),mirror=True):
    v,n=skin(G,P); v=v-[P[0,0],0,P[0,2]]; im=view(v,Fc,yaw,H,W_,c=c,h=h,uv=UV,tex=TX,N=n,front=-1,ss=1); return im[:,::-1] if mirror else im
def strip(G,P,frs,**k): return np.concatenate([frame(G[f],P[f],**k) for f in frs],1)
