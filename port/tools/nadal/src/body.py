# Body of Nadal v2: arms, torso and head are separate closed pieces (shoulder caps, neck tube), so nothing tears or climbs up the
# neck when he bends; sides of the head painted from clean samples instead of the stretched picture.
import uv as U0
from uv import *
from scipy.spatial.transform import Rotation as Ro
import rig as RG
LIFT=3.6                                     # cm the shoulders of the shirt go up (the game's shoulder joint is higher)
def classes():
    n=vnormals(v,f); arm=np.zeros(len(v),int)
    for s in(-1,1):
        S0,E0,W0=[np.array(J[j][s]) for j in('sh','el','wr')]
        def rad(a,b):
            ax=(b-a)/np.linalg.norm(b-a); t=(v-a)@ax; r=v-a-t[:,None]*ax; return t,np.linalg.norm(r,axis=1),(r*n).sum(1)/np.maximum(np.linalg.norm(r,axis=1),1e-6)
        t,r,dt=rad(S0,E0); up=(v[:,1]>.66)&(dt>.0)&(r<.047)&~green&(v[:,0]*s>.075)&(v[:,1]<.832)
        lo=(v[:,1]<=.66)&(v[:,0]*s>.10)&~shirt&(v[:,1]>.40)
        arm[flood(up|lo,np.argmin(np.linalg.norm(v-E0,axis=1)+shirt*9))]=s
    # head: everything reached from the crown without crossing the shirt
    y=v[:,1]; g2=green&(y<.862); hairy=(c.max(1)<85)&~g2&(v[:,2]<.012)&(y>.836)
    skin=~g2&(c.max(1)>=60)&(y>.80)&(v[:,2]>-.045)&(abs(v[:,0])<.07)&(arm==0)
    head=flood((y>.875)|hairy|skin,np.argmax(y))&(arm==0)
    head|=(arm==0)&~g2&(y>.838)&(v[:,2]>-.02)&(abs(v[:,0])<.05)
    return arm,head
def fill(P,B,W,F,cls,push,rings=2):
    """close every hole of a piece with rings that shrink towards a pushed centre"""
    P,B,W=[P],[B],[W]; n0=len(P[0]); nF=[]
    for l in loops(F):
        l=np.array(l)
        if len(l)==3: nF.append(l); continue
        w=W[0][l].mean(0); o=np.argsort(-w)[4:]; w[o]=0; w/=w.sum(); d=push(P[0][l],B[0][l],len(l)); cp,cb=P[0][l].mean(0),B[0][l].mean(0); prev=l
        if len(l)>10:
            for k in range(1,rings):
                a=np.sin(np.pi/2*k/rings); q=np.cos(np.pi/2*k/rings)
                P.append(cp+(P[0][l]-cp)*q+d*a*0); B.append(cb+(B[0][l]-cb)*q+d*a); W.append(W[0][l]*q+w*(1-q)); cur=np.arange(n0,n0+len(l)); n0+=len(l)
                for i in range(len(l)):
                    j=(i+1)%len(l); nF+= [[prev[i],prev[j],cur[i]],[prev[j],cur[j],cur[i]]]
                prev=cur
        P.append(cp[None]);B.append((cb+d)[None]);W.append(w[None])
        for x,y in zip(prev,np.roll(prev,-1)): nF.append([x,y,n0])
        n0+=1
    return np.concatenate(P),np.concatenate(B),np.concatenate(W),np.concatenate([F,np.array(nF).reshape(-1,3)]).astype(int)
def lim4(W):
    W=W.copy(); o=np.argsort(-W,1)[:,4:]; np.put_along_axis(W,o,0,1); W[W<.02]=0; return W/W.sum(1,keepdims=True)
def smooth_edge(P,F,it=4):
    P=P.copy()
    for l in loops(F):
        if len(l)<8: continue
        for _ in range(it): P[l]=.5*P[l]+.25*(P[np.roll(l,1)]+P[np.roll(l,-1)])
    return P
def build(verbose=False):
    arm,head=classes()
    for s in(-1,1): RG.J['sh'][s]=(RG.J['sh'][s][0],.812,RG.J['sh'][s][2])
    P,B0,W0_,names,_,T=RG.rig(); ni={b:k for k,b in enumerate(names)}; y=v[:,1]; x=abs(P[:,0])
    M=np.stack([np.c_[T[b][0],T[b][1]] for b in names]); armb=[ni[a+q] for q in'DG' for a in('B_bras_','B_avant_bras_','B_poignet_')]; hb=[ni['B_cou'],ni['B_tête']]
    def inv(W): Mv=np.einsum('vb,bij->vij',W,M); return np.einsum('vij,vj->vi',np.linalg.inv(Mv[:,:,:3]),P-Mv[:,:,3])
    lift=LIFT*sm((x-6)/9)*sm((P[:,1]-118)/26)+1.0*sm((P[:,1]-125)/20)*(1-sm((x-6)/9))
    # torso: only trunk bones; the edge of the armhole follows the arm a little
    Wt=W0_.copy(); Wt[:,armb+hb]=0; up=y>.80; bad=Wt.sum(1)<.05; Wt[bad]=0; Wt[bad,ni['B_col_04']]=1; Wt/=Wt.sum(1,keepdims=True)
    Bt=inv(Wt)
    Bt[:,1]+=lift
    for s,q in((-1,'D'),(1,'G')):
        a=.30*sm((P[:,0]*s-15)/6)*sm((Bt[:,1]-140)/9); e=np.zeros(len(names)); e[ni['B_bras_'+q]]=1; Wt=Wt*(1-a[:,None])+a[:,None]*e
        R,tr=T['B_bras_'+q]; b0=np.array(fig['B_bras_'+q]); rv=Ro.from_matrix(R.T).as_rotvec(); k=a>.01
        Bt[k]=Ro.from_rotvec(rv*a[k,None]).apply(Bt[k]-b0)+b0
    # head: hair rides on the head, its tips half on the neck
    e1=np.eye(len(names))[ni['B_tête']]; e2=np.eye(len(names))[ni['B_cou']]; e3=np.eye(len(names))[ni['B_col_04']]
    hz=sm((v[:,2]+.030)/.02); hs=.55+.45*sm((y-.842)/.05); fr=sm((y-.835)/.045); hh=hs*(1-hz)+fr*hz
    nk=1-(1-sm((y-.805)/.03))*hz; Wh=(hh[:,None]*e1+(1-hh[:,None])*(nk[:,None]*e2+(1-nk[:,None])*e3)); Bh=P.copy(); Bh[:,1]+=1.0*(1-hh)*hz
    # arms: only arm bones
    out=[]
    vf=lambda k: k[f].all(1)
    for s,q in((-1,'D'),(1,'G')):
        k=arm==s; S0,E0,Wr=[np.array(J[j][s]) for j in('sh','el','wr')]; ax=(E0-S0)/np.linalg.norm(E0-S0); ax2=(Wr-E0)/np.linalg.norm(Wr-E0)
        fo=sm((((v-E0)@ax2+(v-E0)@ax)/2)/.05+.5); pw=sm(((v-Wr)@ax2)/.03+.6); w=np.zeros((len(v),len(names)))
        w[:,ni['B_bras_'+q]]=1-fo; w[:,ni['B_avant_bras_'+q]]=fo*(1-pw); w[:,ni['B_poignet_'+q]]=fo*pw
        k&=(v[:,1]<.822)&(v[:,0]*s>.088); F_=f[vf(k)]; g_=sp.coo_matrix((np.ones(3*len(F_)),(F_.ravel(),np.roll(F_,1,1).ravel())),(len(v),)*2); _,l_=cg.connected_components(g_,False); F_=F_[l_[F_[:,0]]==np.bincount(l_[F_[:,0]]).argmax()]; Ps=smooth_edge(P,F_,5)
        Mv=np.einsum('vb,bij->vij',w,M); Bs=np.einsum('vij,vj->vi',np.linalg.inv(Mv[:,:,:3]),Ps-Mv[:,:,3])
        # the top of the deltoid gets thinner inside the shirt
        b0=np.array(fig['B_bras_'+q]); t=(Bs[:,0]-b0[0])*s; g=np.sqrt(1-np.clip((5-t)/9.5,0,.95)**2); cy,cz=(Bs[k][abs(t[k]-6)<4][:,1:].min(0)+Bs[k][abs(t[k]-6)<4][:,1:].max(0))/2
        Bs[:,1]=cy+(Bs[:,1]-cy)*g-.7; Bs[:,2]=cz+(Bs[:,2]-cz)*g
        if verbose: print('arm',s,k.sum(),'bind x',Bs[k][:,0].min().round(1),Bs[k][:,0].max().round(1),'y top',Bs[k&(t<12)][:,1].max().round(1),'low',Bs[k&(t<12)][:,1].min().round(1),'loops',[len(l) for l in loops(F_)])
        def push(p,b,n,s=s): return np.array([-s*(.8 if abs(b[:,0]).mean()<60 else 0),0.,0.])
        out.append((s,)+fill(Ps,Bs,w,F_,s,push))
    near=head|((arm==0)&~head&(v[:,2]>-.02)&(y>.785)&(abs(v[:,0])<.075))
    # torso + legs: no arm, no head
    kt=(arm==0)&~head; F_=f[vf(kt)]; lab=np.full(len(v),-1)
    g=sp.coo_matrix((np.ones(3*len(F_)),(F_.ravel(),np.roll(F_,1,1).ravel())),(len(v),)*2); _,l=cg.connected_components(g,False); big=np.bincount(l[F_[:,0]]).argmax(); F_=F_[l[F_[:,0]]==big]
    if verbose: print('torso loops',[(len(l),P[l].mean(0).round(1).tolist()) for l in loops(F_) if len(l)>3])
    F_=np.concatenate([F_,f[(near[f].all(1)&head[f].any(1)&(~head[f]).any(1))]])
    def pusht(p,b,n):
        m=b.mean(0); return np.array([-np.sign(m[0])*2.0,0,0]) if abs(m[0])>10 else np.array([0,-2.5,0])
    out.append((0,)+fill(smooth_edge(P,F_,3),smooth_edge(Bt,F_,3),lim4(Wt),F_,0,pusht))
    # head: also the mixed faces of the front neckline (the skin goes on under the collar)
    F_=f[near[f].all(1)&head[f].any(1)]
    Bh2=Bh.copy(); under=near&~head; Bh2[under]=Bt[under]+[0,-.8,0]-np.array([0,0,-.5]); 
    if verbose: print('head loops',[(len(l),P[l].mean(0).round(1).tolist()) for l in loops(F_) if len(l)>3])
    out.append((7,)+fill(P,Bh2,lim4(Wh),F_,7,lambda p,b,n: np.array([0,1.5,0.])))
    # neck tube under the hair
    a=np.linspace(0,2*np.pi,17)[:-1]; pn=[];bn=[];wn=[]
    for y0,rx,rz,z0,h_,n_ in((146,5.6,4.4,7.4,0,0),(151,4.8,4.2,6.4,0,.5),(156,4.4,4.2,5.8,.25,1),(161,4.3,4.2,5.4,.7,1),(166,4.2,4.4,5.2,1,1)):
        q=np.stack([rx*np.sin(a),np.full(16,float(y0)),z0+rz*np.cos(a)],1); pn.append(q); wn.append(np.tile(h_*e1+(1-h_)*(n_*e2+(1-n_)*e3),(16,1)))
    pn=np.concatenate(pn); wn=np.concatenate(wn); fn=[]
    for r_ in range(4):
        for i in range(16): j=(i+1)%16; A_,B_,C_,D_=r_*16+i,r_*16+j,(r_+1)*16+i,(r_+1)*16+j; fn+=[[A_,B_,C_],[B_,D_,C_]]
    out.append((8,pn,pn.copy(),wn,np.array(fn)))
    # one mesh
    Pn,Bn,Wn,Fn,An,pr=[],[],[],[],[],[]; off=0
    for cl,p,b,w,fc in out:
        us=np.unique(fc); mp=np.full(len(p),-1); mp[us]=np.arange(len(us)); fc=mp[fc]; p,b,w=p[us],b[us],w[us]
        fc=fc if cl==8 else fc[:,::-1]
        Pn.append(p);Bn.append(b);Wn.append(lim4(w));Fn.append(fc+off);An.append(np.full(len(p),cl if cl in(-1,1) else 0)); off+=len(p)
        pr.append(np.full(len(fc),{-1:0,1:1,7:7,8:8}.get(cl,2)))
    P,B,W,F,A_,pr=map(np.concatenate,(Pn,Bn,Wn,Fn,An,pr)); c2=srgb_sample(P,-vnormals(P,F))
    low=pr==2; q=parts(P,F,np.zeros(len(P),int),c2); q=np.where((q==7)|(q<2),2,q); pr=np.where(low,q,pr)
    return dict(P=P,B=B,W=W,F=F,arm=A_,names=names,prt=pr)

# ---- colours of the head: front picture on the face, back picture behind, painted sides
def hair(p):
    tri=lambda a:abs((a%2)-1)*2-1
    u=.027*tri(p[:,2]/.034+p[:,0]*6); w=.978+.012*tri((p[:,1]+.25*p[:,2])/.030)
    h=np.clip(samp('back',np.stack([u,w,p[:,2]],1),3),0,255); sk=np.clip((h.max(1)-70)/40,0,1)[:,None]; return h*(1-sk)+np.array([38,30,24.])*sk
def head_colour(p,a,b):
    x,y,z=np.abs(p[:,0]),p[:,1],p[:,2]; th=np.degrees(np.arctan2(x,z+.022))
    wf=(1-sm((th-46)/14))*(1-sm((x-.0335+.008*sm((.897-y)/.02))/.0055)*(1-sm((y-.932)/.008))); wb=sm((th-122)/16)
    H=hair(p)
    # cheek / neck: the tone of the picture at the same height, softened
    sk=0
    for dy,k in((-.012,.15),(-.006,.2),(0,.3),(.006,.2),(.012,.15)):
        yy=np.clip(y+dy,.80,.925); sk=sk+k*(.5*samp('front',np.stack([np.full(len(y),.030),yy,z],1),1)+.5*samp('front',np.stack([np.full(len(y),-.030),yy,z],1),1))
    base=np.array([176,112,76.]); l=sk.max(1,keepdims=True); sk=np.where(l<95,base*.72,sk); sk=.55*sk+.45*base*(.80+.2*sm((y-.80)/.12))[:,None]
    ear=(x>.0425)&(z>-.031)&(z<.006)&(y>.9055)&(y<.946); sk=np.where(ear[:,None],base*(.62+.42*sm((x-.041)/.009))[:,None],sk)
    zl=np.where(y<.9055,-.026,-.031); hm=sm((zl-z)/.004+.5)                       # hair behind the ear
    side=sm((z+.002)/.004)*(1-sm((z-.009)/.005))*sm((y-.905)/.008); hm=np.maximum(hm,side*.85); hm=np.where(ear,0,np.where((x>.0455)&(y<.9055),1,hm))
    s=sk*(1-hm[:,None])+H*hm[:,None]
    q=np.clip((th-46)/90,0,1); hi=.982-.031*q; lo=.944-.015*q; band=sm((y-lo)/.003+.5)*(1-sm((y-hi)/.003+.5)); f_=(y-lo)/(hi-lo)
    W_=(212-26*abs(f_-.5)*2-10*np.sin(f_*17+q*5)-16*q)[:,None]*np.array([1,1,1.01]); s=np.where((y>hi)[:,None],H,s); s=s*(1-band[:,None])+W_*band[:,None]
    # skin or shirt colour on the strands of the back picture -> hair
    r,g,bl=b.T; notw=(b.max(1)-b.min(1)>22)|(b.max(1)>110)&(y<.885); wrong=(b.max(1)>78)&notw&((y<.93))&(z<-.02); b=np.where(wrong[:,None],H,b)
    o=a*wf[:,None]+b*wb[:,None]+s*(1-wf-wb)[:,None]
    # strands beside the face seen from the front, hair tips
    tip=(z<-.030)&(y<.93)&(wb<.5)&(o.max(1)>80)&~ear; return np.where(tip[:,None],H,o)
_old=U0.srgb_sample
def srgb_sample(pts,n,head=None):
    if head is None: return _old(pts,n)
    p=pts*[1,1,-1]/K; a=np.clip(samp('front',p,3),0,255); b=np.clip(samp('back',p,3),0,255); w=np.clip(.5+n[:,2]*-2.2,0,1)[:,None]
    o=a*w+b*(1-w); k=head>.5; o[k]=head_colour(p[k],a[k],b[k]); return np.clip(o,0,255)
U0.srgb_sample=srgb_sample
