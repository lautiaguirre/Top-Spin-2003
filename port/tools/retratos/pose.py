# Poses the bind model: two bone arms with the twist spread along them, closed hand round the racket's handle, head turned.
import numpy as np
from scipy.spatial.transform import Rotation as Ro
nrm=lambda v:np.asarray(v,float)/np.linalg.norm(v)
rv=lambda v,a:Ro.from_rotvec(nrm(v)*np.radians(a)).as_matrix()
def frame(a,b): a=nrm(a); b=np.asarray(b,float); b=nrm(b-a*(a@b)); return np.stack([a,b,np.cross(a,b)],1)
sm=lambda x:(lambda t:t*t*(3-2*t))(np.clip(x,0,1))
class Pose:
    def __init__(s,fig): s.fig={k:np.array(v,float) for k,v in fig.items()}; s.M={}; s.arm={}
    def arm_(s,q,up,fo,fing,thumb,curl=0,claw=0,cl=0):
        """q D (right, x<0) / G; up, fo: directions of upper arm and forearm; fing, thumb: directions of the fingers and of the thumb side"""
        g=-1 if q=='D' else 1; B=lambda b:s.fig[b+q] if b+q in s.fig else s.fig[b+q+' ']; sh,el,wr=B('B_bras_'),B('B_avant_bras_'),B('B_poignet_'); x=np.array([g,0,0.]); fr=np.array([0,0,-1.])
        c0=B('B_clavicule_'); Rc=rv([0,0,1],g*cl); s.M['B_clavicule_'+q]=(Rc,c0-Rc@c0); sh2=Rc@(sh-c0)+c0
        up,fo=nrm(up),nrm(fo); Ru=frame(up,fo-up*(up@fo))@frame(x,fr).T; el2=sh2+up*np.linalg.norm(el-sh); n=np.cross(up,fo); Rf=frame(fo,np.cross(n,fo))@frame(x,fr).T; wr2=el2+fo*np.linalg.norm(wr-el); Rh=frame(fing,thumb)@frame(x,fr).T
        def twist(R0,R1,ax):                                  # angle about the bone between two rotations
            d=R0.T@R1; v=d@fr; v=v-x*(x@v); return np.degrees(np.arctan2(np.cross(fr,v)@x,fr@v))
        Rm=rv(np.cross(x,up),np.degrees(np.arccos(np.clip(x@up,-1,1)))) if abs(x@up)<.9999 else np.eye(3)
        s.arm[q]=dict(sh=sh,el=el,wr=wr,sh2=sh2,el2=el2,Ru=Ru,Rf=Rf,x=x,tu=twist(Ru,Rm,x),tf=twist(Rf,Rh,x),lu=np.linalg.norm(el-sh),lf=np.linalg.norm(wr-el)); s.hand=(Rh,wr,wr2)
        s.M['B_poignet_'+q]=(Rh,wr2-Rh@wr); z=g*np.array([0,0,1.])
        for k in range(1,6):
            R,o,o2=Rh,wr,wr2; nm='B_main_%02d_%s'%(k,q); s.M[nm]=s.M[nm+' ']=(Rh,wr2-Rh@wr)
            for j in range(1,5):
                b=nm+'_%02d'%j
                if b not in s.fig: break
                p=s.fig[b]; p2=R@(p-o)+o2
                if k==1: R=R@rv([0,-g*.5,-g*1.],(claw,claw*.7,claw*.5,0)[j-1])   # thumb folds towards the palm
                else: R=R@rv([0,0,-g*1.],(curl*.9,curl,curl*.75,0)[j-1])
                s.M[b]=(R,p2-R@p); o,o2=p,p2
        return s
    def racket(s,q,ax,at=(8.5,-2.6,0),face=(0,.2,-1),hold=6):
        """at = point of the palm (from the wrist, hand's axes in the bind pose); ax = where the head points, face = side of the strings seen (body's axes)"""
        g=-1 if q=='D' else 1; Rh,_,wr2=s.hand; b=np.array([-79.-hold,152.0,-3.0]); R=frame(ax,face)@frame([-1,0,0],[0,1,0]).T; s.M['B_raquette_01']=(R,wr2+Rh@(np.array(at)*[g,1,1])-R@b); return s
    def turn(s,yaw=0,pitch=0,roll=0):
        """head; the neck takes part of it. yaw>0 = towards the right of the picture"""
        R=Ro.from_euler('yxz',[-yaw,-pitch,roll],degrees=True); c=s.fig['B_cou']; h=[k for k in s.fig if k.startswith('B_t') and '_D' not in k and '_G' not in k][0]; half=Ro.from_rotvec(R.as_rotvec()*.45).as_matrix(); s.M['B_cou']=(half,c-half@c); c1=s.fig[h]; c2=half@(c1-c)+c; R=R.as_matrix()
        for k,p in s.fig.items():
            if k.startswith('B_') and p[1]>158 and abs(p[0])<12 and k!='B_cou' and 'raquette' not in k: s.M[k]=(R,c2-R@c1)
        return s
    def lean(s,z=0,y=0,x=0):
        """whole body: y = turn (degrees), z = lean sideways"""
        s.G=Ro.from_euler('yxz',[-y,x,z],degrees=True).as_matrix(); return s
    def apply(s,o):
        P,N=np.zeros_like(o['P']),np.zeros_like(o['N']); c=np.array([0,100,5.])
        for k,(p,n,I) in enumerate(zip(o['P'],o['N'],o['I'])):
            for b,w in I:
                q=b.strip()[-1]; a=s.arm.get(q) if b.startswith(('B_bras_','B_avant_bras_')) else None
                if a is None:
                    m=s.M.get(b); P[k]+=w*(p if m is None else m[0]@p+m[1]); N[k]+=w*(n if m is None else m[0]@n)
                elif b.startswith('B_bras'): t=(p-a['sh'])@a['x']/a['lu']; R=a['Ru']@rv(a['x'],a['tu']*(1-sm(t/.8))); P[k]+=w*(R@(p-a['sh'])+a['sh2']); N[k]+=w*(R@n)
                else: t=(p-a['el'])@a['x']/a['lf']; R=a['Rf']@rv(a['x'],a['tf']*sm((t-.1)/.85)); P[k]+=w*(R@(p-a['el'])+a['el2']); N[k]+=w*(R@n)
        return dict(o,P=(P-c)@s.G.T+c,N=N@s.G.T)
