import sys,struct,re,numpy as np
class Anim: pass
def parse(d):
    U=lambda o,n:struct.unpack_from('<%dI'%n,d,o)
    pos=[m.start() for m in re.finditer(b'ANI-RA9\0',d)]
    h=0x2c; ids=U(0xc+8+16,1)
    names=d[0x2c:0x140].split(b'\0')[:26]
    par=[]; o=0x140
    pr=struct.unpack_from('<52i',d,o); par=[pr[2*k] for k in range(26)]
    A=[]
    for i,p in enumerate(pos):
        a=Anim(); a.p=p; a.end=pos[i+1]-12 if i+1<len(pos) else None; a.nf=U(p+0x20,1)[0]; b=p+0x6c
        a.f0=struct.unpack_from('<f',d,p+8)[0]; a.h=U(p+8,25)
        a.qo=p+0x5c+a.h[16]; q=np.frombuffer(d,'<u2',a.nf*78,a.qo).reshape(a.nf,26,3).astype(float); x=(q-32768)/32767
        a.w2=1-(x**2).sum(2); a.q=np.concatenate([x,np.sqrt(np.clip(a.w2,0,1))[...,None]],2)
        a.base=np.frombuffer(d,'<f4',78,b+4*a.nf).reshape(26,3)
        eo=b+4*a.nf+312; a.eo=eo; T=np.repeat(a.base[None],a.nf,0).astype(float)
        for k in range(a.nf):
            s,_,c=struct.unpack_from('<HBB',d,b+4*k)
            if k: T[k]=T[k-1]
            for j in range(c):
                bn=U(eo+16*(s+j),1)[0]&0xffff
                if bn<26: T[k,bn]=struct.unpack_from('<3f',d,eo+16*(s+j)+4)
        a.T=T; to=a.qo+a.nf*156; n=a.h[19]//4; a.yaw=np.frombuffer(d,'<f4',n,to); a.mv=np.frombuffer(d,'<f4',3*n,to+4*n).reshape(-1,3)
        A.append(a)
    return names,par,A,pos
def qm(q):
    x,y,z,w=np.moveaxis(q,-1,0); return np.stack([1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w),2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w),2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)],-1).reshape(q.shape[:-1]+(3,3))
def fk(a,par,conj=False):
    R=qm(a.q); 
    if conj: R=np.swapaxes(R,-1,-2)
    G=np.zeros_like(R); P=np.zeros((a.nf,26,3))
    for b in range(26):
        p=par[b]
        if p<0: G[:,b]=R[:,b]; P[:,b]=a.T[:,b]
        else: G[:,b]=G[:,p]@R[:,b]; P[:,b]=P[:,p]+np.einsum('nij,nj->ni',G[:,p],a.T[:,b])
    return G,P
def euler(d,a,order='xyz',sc=np.pi/32768):
    s=np.frombuffer(d,'<i2',a.nf*78,a.qo).reshape(a.nf,26,3)*sc
    c,s_=np.cos(s),np.sin(s); I=np.zeros(s.shape[:2]+(3,3)); 
    def ax(k):
        M=np.zeros_like(I); i,j=(k+1)%3,(k+2)%3; M[...,k,k]=1; M[...,i,i]=M[...,j,j]=c[...,k]; M[...,i,j]=-s_[...,k]; M[...,j,i]=s_[...,k]; return M
    R=None
    for ch in order: m=ax('xyz'.index(ch)); R=m if R is None else R@m
    return R
def fkR(a,par,R):
    G=np.zeros_like(R); P=np.zeros((a.nf,26,3))
    for b in range(26):
        p=par[b]
        if p<0: G[:,b]=R[:,b]; P[:,b]=a.T[:,b]
        else: G[:,b]=G[:,p]@R[:,b]; P[:,b]=P[:,p]+np.einsum('nij,nj->ni',G[:,p],a.T[:,b])
    return G,P
