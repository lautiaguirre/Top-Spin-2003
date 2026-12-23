import struct,numpy as np
from anim import *
BR_,AV,PO,RK=8,9,10,25; CL=7
def nrm(x): return x/np.maximum(np.linalg.norm(x,axis=-1,keepdims=True),1e-9)
def m2q(R):
    from scipy.spatial.transform import Rotation as Ro
    return Ro.from_matrix(R).as_quat()
def q2m(q):
    from scipy.spatial.transform import Rotation as Ro
    return Ro.from_quat(q).as_matrix()
def slerpR(A,B,w):
    from scipy.spatial.transform import Rotation as Ro
    a=Ro.from_matrix(A); r=(a.inv()*Ro.from_matrix(B)).as_rotvec(); return (a*Ro.from_rotvec(r*w)).as_matrix()
def cr(t,ks,vs):
    """Catmull-Rom through the keys"""
    ks=np.array(ks,float); vs=np.array(vs,float); t=min(max(t,ks[0]),ks[-1]); i=min(max(np.searchsorted(ks,t,'right')-1,0),len(ks)-2)
    h=ks[i+1]-ks[i]; u=(t-ks[i])/h
    def tan(j):
        if j==0: return (vs[1]-vs[0])/(ks[1]-ks[0])
        if j==len(ks)-1: return np.zeros_like(vs[0])
        return (vs[j+1]-vs[j-1])/(ks[j+1]-ks[j-1])
    m0,m1=tan(i)*h,tan(i+1)*h
    return (2*u**3-3*u**2+1)*vs[i]+(u**3-2*u**2+u)*m0+(-2*u**3+3*u**2)*vs[i+1]+(u**3-u**2)*m1
def smo(x): x=min(max(x,0),1); return x*x*(3-2*x)
def rmin(a,b):
    a,b=nrm(a),nrm(b); v=np.cross(a,b); c=a@b
    if c<-.999: return np.eye(3)
    X=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]]); return np.eye(3)+X+X@X/(1+c)
# seconds after contact: hand (right, up, front) from the neck in cm; racket direction (hand -> head) in the same frame
KEYS=[(.10,( 26,  8, 44),( .10, .75, .65)),
      (.18,( 20, 26, 28),(-.25, .97, .00)),
      (.26,( 14, 33,  8),(-.55, .45,-.70)),
      (.36,( 20, 27, -4),(-.10,-.15,-.98)),
      (.48,( 27, 20, -2),( .35,-.60,-.72)),
      (.62,( 27, 14,  6),( .30,-.45,-.84))]
def lasso(a,par,tc,rkdir,hinge,keys=KEYS,t0=.02,t1=.10,t2=.60,t3=.95,lean=9.,amp=1.):
    """a: Anim (30 Hz keys); tc: contact in seconds; returns new local rotations q and racket positions"""
    G,P=fk(a,par); R=qm(a.q).copy(); T=a.T.copy(); nf=a.nf
    c=int(round(tc*30)); K=G[c,PO].T@G[c,RK]; off=G[c,PO].T@(P[c,RK]-P[c,PO])
    Rk=None
    for f in range(c,nf):
        t=f/30-tc; w=smo((t-t0)/(t1-t0))*(1-smo((t-t2)/(t3-t2)))*amp
        if w<=0: continue
        # trunk: slight lean back while the racket is over the head
        from scipy.spatial.transform import Rotation as Ro
        l=lean*w*smo(t/.2)
        if l:
            ax=nrm(np.cross([0,1,0],1.*(P[f,12]-P[f,8])));  # horizontal, across? -> front axis helper
            r_=nrm((P[f,8]-P[f,12])*[1,0,1]); 
            for b in(2,3):
                Gp=G[f,par[b]]; D=Ro.from_rotvec(np.radians(-l/2)*r_*LEANS).as_matrix(); R[f,b]=Gp.T@D@Gp@R[f,b]
                g,p=fk1(R[f],T[f],par); G[f],P[f]=g,p
        r=nrm((P[f,8]-P[f,12])*[1,0,1]); u=np.array([0,1.,0]); fr=np.cross(r,u)*FRONT
        M=np.stack([r,u,fr],1); neck=P[f,5]
        h=cr(t,[k[0] for k in keys],[k[1] for k in keys]); dr=nrm(cr(t,[k[0] for k in keys],[k[2] for k in keys]))
        W=neck+M@h; dw=M@dr; Sh=P[f,8]
        L1,L2=T[f,AV,0],T[f,PO,0]; v=W-Sh; D=np.linalg.norm(v); mx=.985*(L1+L2)
        if D>mx: v*=mx/D; D=mx; W=Sh+v
        D=max(D,abs(L1-L2)+8); e=v/np.linalg.norm(v)
        pole=M@nrm(np.array([.75,.15,.75])); pp=nrm(pole-(pole@e)*e)
        ca=(L1*L1+D*D-L2*L2)/(2*L1*D); E_=Sh+e*L1*ca+pp*L1*np.sqrt(max(0,1-ca*ca))
        x1=nrm(E_-Sh); x2=nrm(W-E_); n=nrm(np.cross(x1,x2))
        def fr_(x): 
            B=np.stack([np.array([1.,0,0]),hinge,np.cross([1.,0,0],hinge)],1); C=np.stack([x,n,np.cross(x,n)],1); return C@B.T
        Gb,Gf=fr_(x1),fr_(x2)
        # racket: carried by the shortest turn from the previous frame
        prev=G[c,RK] if Rk is None else Rk; Rk=rmin(prev@rkdir,dw)@prev; Gh=Rk@K.T
        rel=Gf.T@Gh; rv=Ro.from_matrix(rel).as_quat(); tw=2*np.arctan2(rv[0],rv[3]); tw=(tw+np.pi)%(2*np.pi)-np.pi
        Gf=Gf@Ro.from_rotvec([tw*.6,0,0]).as_matrix()
        new={BR_:G[f,CL].T@Gb,AV:Gb.T@Gf,PO:Gf.T@Gh}
        Ko=G[f,PO].T@G[f,RK]; oo=G[f,PO].T@(P[f,RK]-P[f,PO])
        for b in new: R[f,b]=slerpR(R[f,b],new[b],w)
        g,p=fk1(R[f],T[f],par); Kw=slerpR(Ko,K,w); R[f,RK]=g[PO]@Kw; T[f,RK]=p[PO]+g[PO]@(oo*(1-w)+off*w)
    return R,T
LEANS=1.; FRONT=1.
def fk1(R,T,par):
    G=np.zeros((26,3,3)); P=np.zeros((26,3))
    for b in range(26):
        p=par[b]
        if p<0: G[b]=R[b]; P[b]=T[b]
        else: G[b]=G[p]@R[b]; P[b]=P[p]+G[p]@T[b]
    return G,P
def fkall(R,T,par):
    x=[fk1(R[f],T[f],par) for f in range(len(R))]; return np.array([i[0] for i in x]),np.array([i[1] for i in x])
