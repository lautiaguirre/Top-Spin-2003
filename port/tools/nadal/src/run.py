import numpy as np
from scipy.spatial.transform import Rotation as Ro
from anim import *
from lasso import nrm,fk1,fkall
Z=np.array([0,0,1.])
def frame(x,n): return np.stack([x,np.cross(n,x),n],1)     # columns: bone x, y, hinge z
def limb(R,G,P,T,ids,W,pole,Gend,f):
    """two-bone IK: ids=(upper,lower,end); end joint to W; end keeps world rotation Gend"""

    u,l,e=ids; Sh=P[f,u]; L1,L2=np.linalg.norm(T[f,l]),np.linalg.norm(T[f,e]); v=W-Sh; D=np.linalg.norm(v); mx=.992*(L1+L2)
    if D>mx: v=v*mx/D; D=mx
    ax=nrm(v); pp=nrm(pole-(pole@ax)*ax); ca=(L1*L1+D*D-L2*L2)/(2*L1*D); E=Sh+ax*L1*ca+pp*L1*np.sqrt(max(0,1-ca*ca))
    return nrm(E-Sh),nrm(Sh+v-E)
def run(a,par,drop=7.,lean=8.,hand=(25,-20,27),dirr=(.12,.95,-.28),pump=.45):
    G,P=fk(a,par); R=qm(a.q).copy(); T=a.T.copy(); nf=a.nf; mv=a.mv.sum(0); mv=nrm(mv*[1,0,1])
    # how the original hand swings around its mean, in the chest frame
    def chest(P,f): r=nrm((P[f,8]-P[f,12])*[1,0,1]); return np.stack([r,[0,1.,0],np.cross(r,[0,1.,0])],1)
    H=np.array([chest(P,f).T@(P[f,10]-P[f,5]) for f in range(nf)]); H-=H[:-1].mean(0)
    leg0=[(P[f,[18,23]].copy(),G[f,[18,23]].copy()) for f in range(nf)]
    for f in range(nf):
        knee=[P[f,k]-.5*(P[f,h]+P[f,n]) for h,k,n in((16,17,18),(21,22,23))]
        gfix=[(G[f,16].copy(),G[f,17].copy()),(G[f,21].copy(),G[f,22].copy())]
        K=G[f,10].T@G[f,25]; off=G[f,10].T@(P[f,25]-P[f,10]); T[f,0]=T[f,0]-[0,drop,0]
        # trunk lean towards where he runs
        axl=np.cross([0,1.,0],mv)
        for b in(2,3):
            g,_=fk1(R[f],T[f],par); Gp=g[par[b]]; D=Ro.from_rotvec(np.radians(lean/2)*axl).as_matrix(); R[f,b]=Gp.T@D@Gp@R[f,b]
        g,p=fk1(R[f],T[f],par)
        # head stays level
        Gp=g[5]; R[f,6]=Gp.T@Ro.from_rotvec(np.radians(-lean*.8)*axl).as_matrix()@Gp@R[f,6]
        # legs: the feet do not move
        for (u,l,e),kn,(gu,gl),k in(((16,17,18),knee[0],gfix[0],0),((21,22,23),knee[1],gfix[1],1)):
            W,Ge=leg0[f][0][k],leg0[f][1][k]; pole=kn if np.linalg.norm(kn)>3 else mv*5
            x1,x2=limb(R,None,p[None],T[f][None],(u,l,e),W,pole,Ge,0)
            from lasso import rmin
            g1=rmin(gu[:,0],x1)@gu; g2=rmin(gl[:,0],x2)@gl
            R[f,u]=g[par[u]].T@g1; R[f,l]=g1.T@g2; R[f,e]=g2.T@Ge
        g,p=fk1(R[f],T[f],par)
        # racket arm: hand in front of the chest, racket up by the head
        r=nrm((p[8]-p[12])*[1,0,1]); M=np.stack([r,[0,1.,0],np.cross(r,[0,1.,0])],1)
        W=p[5]+M@(np.array(hand,float)+pump*H[f]*[.7,.8,1]); dw=M@nrm(np.array(dirr)+[0,0,-.006*H[f,2]])
        pole=M@nrm(np.array([.9,-.8,-.35])); x1,x2=limb(R,None,p[None],T[f][None],(8,9,10),W,pole,None,0); n=nrm(np.cross(x1,x2))
        g1,g2=frame(x1,n),frame(x2,n)
        # strings facing sideways
        z=dw; y=nrm(np.cross(z,M[:,2])); Rk0=g2@K; 
        best=None
        for s in np.radians(np.arange(0,360,15)):
            c=np.stack([np.cos(s)*y+np.sin(s)*np.cross(z,y),np.cross(z,np.cos(s)*y+np.sin(s)*np.cross(z,y)),z],1); gh=c@K.T; an=np.linalg.norm(Ro.from_matrix(g2.T@gh).as_rotvec()*[.55,1,1])
            if SPIN.get(id(a)) is None: 
                if best is None or an<best[0]: best=(an,s)
        s=SPIN.setdefault(id(a),best[1] if best else 0) if best else SPIN[id(a)]
        yy=np.cos(s)*y+np.sin(s)*np.cross(z,y); Rk=np.stack([yy,np.cross(z,yy),z],1); gh=Rk@K.T
        rv=Ro.from_matrix(g2.T@gh).as_quat(); tw=2*np.arctan2(rv[0],rv[3]); tw=(tw+np.pi)%(2*np.pi)-np.pi; g2=g2@Ro.from_rotvec([tw*.6,0,0]).as_matrix()
        R[f,8]=g[7].T@g1; R[f,9]=g1.T@g2; R[f,10]=g2.T@gh; g,p=fk1(R[f],T[f],par); R[f,25]=g[10]@K; T[f,25]=p[10]+g[10]@off
    return R,T
SPIN={}
DROP=7.
