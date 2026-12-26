# Drawings of the animations with Djokovic's model:  pose.py <S> out.png <yaws> <ids>   (S\Player.art, S\Player.evx, S\out\PlayerLod01.ooo)
from base import *
import anim as an, zlib
from scipy.spatial.transform import Rotation as Ro
NID=1083
def load(p=None):
    d=open(p or S+'/Player.art','rb').read(); names,par,A,pos=an.parse(d); idm=struct.unpack_from('<%di'%NID,d,len(d)-4*NID); return d,[n.decode('latin1') for n in names],par,A,idm
def bones():
    d=open(S+'/Men.fig','rb').read(); n=struct.unpack_from('<I',d,4)[0]; o={}
    for k in range(n):
        r=struct.unpack_from('<10fI',d,8+44*k); q=np.array(r[6:10]); o[d[8+n*44+r[10]:].split(b'\0')[0].decode('latin1')]=(an.qm(q/np.linalg.norm(q)),np.array(r[:3]))
    return o
fig=bones()
EV=open(S+'/Player.evx','rb').read()
def contact(d,a):
    o=a.qo+a.nf*156+a.h[19]*4; n=a.h[11]; ft=struct.unpack_from('<%di'%(6+4*n),d,o)
    for k in range(n):
        t,i,s,e=ft[6+4*k:10+4*k]
        if struct.unpack_from('<2I',EV,0x20+8*i)[1]: return s
class Body:
    def __init__(s,NM):
        L,te=objs(S+'/out/PlayerLod01.ooo',S+'/out/Tex.pak'); L=[o for o in L if o['tex'] and 'CIL' not in o['name'] and 'raquette' not in o['name'].lower()]
        T={o['tex']:dec(te[o['tex']]) for o in L}; V=[];F=[];C=[];W=[];off=0
        def own(b):
            if b in NM: return NM.index(b)
            return NM.index('B_poignet_D') if b.endswith('_D') and fig[b][1][0]<-60 else NM.index('B_poignet_G') if b.endswith('_G') and fig[b][1][0]>60 else NM.index(next(n for n in NM if n.startswith('B_t')))
        for o in L:
            t=T[o['tex']]; q=o['U']; h,w=t.shape[:2]; c=t[(q[:,1]%1*h).astype(int)%h,(q[:,0]%1*w).astype(int)%w,:3]
            w_=np.zeros((len(o['P']),26))
            for k,i in enumerate(o['I']):
                for b,x in i: w_[k,own(b)]+=x
            V.append(o['P']);C.append(c);W.append(w_);F.append(o['F']+off);off+=len(o['P'])
        s.V,s.C,s.W,s.F=np.concatenate(V),np.concatenate(C).astype(float),np.concatenate(W),np.concatenate(F)
        s.R=np.array([fig[n][0] for n in NM]); P=np.array([fig[n][1] for n in NM]); s.X=np.einsum('bji,vbj->vbi',s.R,s.V[:,None]-P[None])
    def pose(s,G,P): return ((np.einsum('bij,vbj->vbi',G,s.X)+P[None])*s.W[...,None]).sum(1)
def frame(B,G,P,yaw,H,W_,h,c=(0,95,0)):
    v=B.pose(G,P); o=np.array([P[0,0],0,P[0,2]]); v=v-o; im=view(v.astype(np.float32),B.F,yaw,H,W_,c=c,h=h,vcol=B.C,front=-1)
    # racket: throat, ring and strings plane drawn on top, thin where it is behind the body
    z=G[25][:,2]; x=G[25][:,0]; y=G[25][:,1]; p=P[25]-o; s,co=np.sin(yaw),np.cos(yaw); k=H/h
    def pr(q): q=q-np.array(c); return (int(16*(W_/2+(q[0]*co-q[2]*s)*k)),int(16*(H/2-q[1]*k)))
    ax=RAX[0]@np.stack([x,y,z]); sd=RAX[1]@np.stack([x,y,z]); a=np.linspace(0,2*np.pi,25); cen=p+ax*50
    cv2.line(im,pr(p),pr(p+ax*34),(255,140,0),2,cv2.LINE_AA,4)
    cv2.polylines(im,[np.array([pr(cen+ax*16*np.cos(t)+sd*12*np.sin(t)) for t in a])],True,(255,255,0),2,cv2.LINE_AA,4)
    return im[:,::-1].copy()
RAX=np.array([0,0,1.]),np.array([1.,0,0])
OFF=[-24,-16,-10,-5,0,5,10,16,22,30,42]
def strip(B,G,P,c,yaw,tag,off=OFF,H=170,W_=120,h=215):
    nf=len(G); im=np.concatenate([frame(B,G[f],P[f],yaw,H,W_,h) for f in [min(max((c+o)//2,0),nf-1) for o in off]],1); cv2.putText(im,tag,(3,14),0,.45,(255,255,0),1); return im
if __name__=='__main__':
    d,NM,par,A,idm=load(sys.argv[5] if len(sys.argv)>5 else None); B=Body(NM); out=[]
    for i in map(int,sys.argv[4].split(',')):
        a=A[idm[i]]; G,P=an.fk(a,par); c=contact(d,a)
        for y in map(float,sys.argv[3].split(',')):
            out.append(strip(B,G,P,c if c is not None else 0,y,'%d nf%d c%s'%(i,a.nf,c),OFF if c is not None else [round(2*x) for x in np.linspace(0,a.nf-1,11)]))
    Image.fromarray(np.concatenate(out,0)).save(sys.argv[2])
