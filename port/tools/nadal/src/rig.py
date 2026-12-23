from seg import *
sys.path.insert(0,'port/tools/federer')
from convert import read_fig,crc
from ooo import read_ooo,STRIDE
import struct
from scipy.spatial import cKDTree
K=182.2; fig=read_fig(S+'/Men.fig'); hm={crc(n):n for n in fig}
def decode(o):
    """pos, nrm, uv, [(bone,w)..] of a skinned object, all batches; tris"""
    P=[];Nn=[];U=[];I=[]; pal=[hm.get(struct.unpack_from('<I',x)[0]) for x in o['7e']]; bases=[]
    for fmt,cnt,data in o['vb']:
        bases.append(len(P)); nw={0xe:2,0xf:3,0x10:4}[fmt]; st=STRIDE[fmt]
        for k in range(cnt):
            r=struct.unpack_from('<8f',data,st*k); w=list(struct.unpack_from('<%df'%(nw-1),data,st*k+32)); w.append(1-sum(w))
            ix=struct.unpack_from('<%dH'%nw,data,st*k+32+4*(nw-1))
            P.append(r[:3]);Nn.append(r[3:6]);U.append(r[6:8]);I.append([(pal[i],a) for i,a in zip(ix,w) if a>1e-3])
    return np.array(P),np.array(Nn),np.array(U),I
smp=read_ooo(open(S+'/x/Sampras00/PlayerLod00.ooo','rb').read())
def ref():
    P=[];I=[]
    for o in smp['objs']:
        nm=o['mesh']['name'].decode('latin1')
        if o['kind']==0x9b and any(k in nm for k in('VET___','GNX','JMB','CHS','CHT','CSS','EPL','TRS')) :
            p,_,_,i=decode(o); P.append(p); I+=i
    return np.concatenate(P),I
# joints of the figure (its own units) and of the skeleton
J={'sh':{-1:(-.107,.800,-.037),1:(.102,.800,-.037)},'el':{-1:(-.138,.655,-.049),1:(.134,.655,-.049)},'wr':{-1:(-.152,.525,-.024),1:(.148,.525,-.024)}}
def flip(p): p=np.asarray(p,float)*K; return p*[1,1,-1]
def rot(a,b):
    a=a/np.linalg.norm(a); b=b/np.linalg.norm(b); x=np.cross(a,b); c=a@b
    X=np.array([[0,-x[2],x[1]],[x[2],0,-x[0]],[-x[1],x[0],0]]); return np.eye(3)+X+X@X/(1+c)
def sm(x): x=np.clip(x,0,1); return x*x*(3-2*x)
def rig():
    nv=len(v); P=flip(v); arm=np.zeros(nv,int)
    for s in(-1,1):
        seed=np.argmin(np.linalg.norm(v-J['el'][s],axis=1)+shirt*9); arm[flood(~shirt,seed)]=s
    T={}                                   # bone -> (R,t): bind -> figure pose
    I3=np.eye(3)
    # leg/head/torso offsets measured on the figure
    for b in('B_Bassin','B_col_01','B_col_02','B_col_03','B_col_04','B_clavicule_D','B_clavicule_G','B_cou','B_tête'): T[b]=(I3,np.zeros(3))
    def seg_(bones,p0,p1,b0,b1):
        R=rot(b1-b0,p1-p0)
        for b in bones: T[b]=(R,p0-R@b0)
    legs={}
    for s,q in((-1,'D'),(1,'G')):
        m=lambda y,h=.012:(abs(v[:,1]-y)<h)&(np.sign(v[:,0]+.002)==s)&(arm==0)
        mid=lambda y:np.r_[(v[m(y)][:,0].min()+v[m(y)][:,0].max())/2,y,(v[m(y)][:,2].min()+v[m(y)][:,2].max())/2]
        hip=np.array([s*.047-.002,.538,-.022]); kn=mid(.27); kn[1]=.29; an=mid(.095); an[1]=.06
        a=[np.array(fig['B_%s_%s'%(b,q)]) for b in('cuisse','jambe','pied')]
        kn[2]=kn[2]*.5+.5*(-(a[1][2])/K)     # the knee joint sits in front of the calf centre
        h,k,n_=flip(hip),flip(kn),flip(an); 0 and print(q,'hip',h.round(1),'knee',k.round(1),'ankle',n_.round(1),'bind',[x for x in np.round(a,1).tolist()])
        seg_(['B_cuisse_'+q,'B_Hanche_'+q],h,k,a[0],a[1]); seg_(['B_jambe_'+q],k,n_,a[1],a[2])
        T['B_pied_'+q]=T['B_orteil_'+q]=(I3,n_-a[2])
        A=[np.array(fig['B_%s_%s'%(b,q)]) for b in('bras','avant_bras','poignet')]
        S0,E0,W0=[flip(J[j][s]) for j in('sh','el','wr')]
        seg_(['B_bras_'+q],S0,E0,A[0],A[1]); seg_(['B_avant_bras_'+q,'B_poignet_'+q],E0,W0,A[1],A[2])
    # weights: 1) torso + legs from Sampras (nearest vertices), arms removed
    rp,ri=ref(); names=sorted(T); ni={b:k for k,b in enumerate(names)}; par={'B_Hanche_D':'B_cuisse_D','B_Hanche_G':'B_cuisse_G'}
    RW=np.zeros((len(rp),len(names))); miss=set()
    for k,i in enumerate(ri):
        for b,a in i:
            if b in ni: RW[k,ni[b]]+=a
            else: miss.add(b)
    0 and print('ref bones',sorted({b for i in ri for b,_ in i}),'unmapped',miss)
    armb=[ni[b+q] for q in'DG' for b in('B_bras_','B_avant_bras_','B_poignet_')]
    RW[:,armb]=0; ok=RW.sum(1)>.3; rp,RW=rp[ok],RW[ok]/RW[ok].sum(1,keepdims=True)
    q=P.copy()                             # rough bind position of the legs
    for _ in range(3):
        dd,ii=cKDTree(rp).query(q,k=8); w=1/(dd+.5)**2; w/=w.sum(1,keepdims=True); W=(RW[ii]*w[...,None]).sum(1)
        M=np.stack([np.c_[T[b][0],T[b][1]] for b in names]); Mv=np.einsum('vb,bij->vij',W,M); q=np.einsum('vij,vj->vi',np.linalg.inv(Mv[:,:,:3]),P-Mv[:,:,3])
    # legs never share weights across sides
    A=sp.coo_matrix((np.ones(2*len(E)),(np.r_[E[:,0],E[:,1]],np.r_[E[:,1],E[:,0]])),(nv,nv)).tocsr(); D=sp.diags(1/np.asarray(A.sum(1)).ravel())@A
    for _ in range(6): W=.5*W+.5*(D@W)
    # head / neck
    y=v[:,1]; head=(y>.875)|((y>.80)&(c.max(1)<75)&(~shirt|(y>.86)))|((y>.835)&(v[:,2]>-.02)&(y>.86))
    h=sm((y-.835)/.045); hair=(c.max(1)<80)&(y>.825)&~((abs(v[:,0])>.066)); h[hair&(y>.85)]=1
    e=np.zeros(len(names)); e[ni['B_tête']]=1; e2=np.zeros(len(names)); e2[ni['B_cou']]=1
    neck=sm((y-.815)/.03)*(abs(v[:,0])<.07); W=W*(1-neck[:,None])+neck[:,None]*e2; W=W*(1-h[:,None])+h[:,None]*e
    # 2) arms: harmonic weight across the armhole
    HH={}
    for s,q_ in((-1,'D'),(1,'G')):
        S0=np.array(J['sh'][s]);E0=np.array(J['el'][s]);W0=np.array(J['wr'][s])
        ax=(E0-S0)/np.linalg.norm(E0-S0); t=(v-S0)@ax; r=np.linalg.norm(v-S0,axis=1)
        one=(arm==s)&(t>.055); zero=(arm!=s)&((r>.05)|(v[:,1]<.775)|(v[:,0]*s<.075))
        hh=np.where(one,1.,0.); free=~one&~zero
        L=sp.eye(nv).tocsr()-D; L=L[free]; import scipy.sparse.linalg as sl
        hh[free]=sl.spsolve(L[:,free].tocsc(),-(L[:,~free]@hh[~free]))
        ax2=(W0-E0)/np.linalg.norm(W0-E0); te=((v-E0)@ax2+(v-E0)@ax)/2; fo=sm(te/.05+.5)*(arm==s)
        tw=(v-W0)@ax2; pw=sm(tw/.03+.6)*(arm==s)
        # smooth profile along the upper arm: 0 at the armhole -> 1 at the middle of the deltoid
        hh=np.where(arm==s,sm((t+.05)/.105),hh*.3)
        for _ in range(10): hh=np.where((arm==s)&(t>.075)|zero,hh,.5*hh+.5*(D@hh))
        ring=(arm==s)&((A@((arm!=s).astype(float)))>0); ring2=(arm==s)&~ring&((A@ring.astype(float))>0)
        up=v[:,1]>.755; hh=np.where(ring&up,hh*.7,np.where(ring2&up,hh*.9,hh)); HH[s]=hh
        w=np.zeros((nv,len(names))); w[:,ni['B_bras_'+q_]]=1-fo; w[:,ni['B_avant_bras_'+q_]]=fo*(1-pw); w[:,ni['B_poignet_'+q_]]=fo*pw
        W=W*(1-hh[:,None])+w*hh[:,None]
    o=np.argsort(-W,1)[:,4:]; np.put_along_axis(W,o,0,1); W[W<.02]=0; W/=W.sum(1,keepdims=True)
    Mv=np.einsum('vb,bij->vij',W,M); B_=np.einsum('vij,vj->vi',np.linalg.inv(Mv[:,:,:3]),P-Mv[:,:,3])
    # shoulders: average of the exact inverse and of a rotation interpolated by the arm weight (no volume jump in T pose)
    from scipy.spatial.transform import Rotation as Ro
    for s,q_ in((-1,'D'),(1,'G')):
        hh=HH[s]; R,tr=T['B_bras_'+q_]; S0=flip(J['sh'][s]); b0=np.array(fig['B_bras_'+q_]); rv=Ro.from_matrix(R.T).as_rotvec()
        k=(hh>.01)&(hh<.995); q=Ro.from_rotvec(rv*hh[k,None]).apply(P[k]-S0)+S0+(b0-S0)*hh[k,None]
        B_[k]=.15*B_[k]+.85*q
    return P,B_,W,names,arm,T
def pose(Bp,W,names,ang,fwd=0):
    """LBS test pose: both arms rotated down by ang degrees (and forward)"""
    from scipy.spatial.transform import Rotation as Ro
    M=np.tile(np.eye(3,4),(len(names),1,1))
    for s,q in((-1,'D'),(1,'G')):
        R=Ro.from_euler('zy',[-s*ang,s*fwd],degrees=True).as_matrix(); p=np.array(fig['B_bras_'+q])
        for b in('bras','avant_bras','poignet'): M[names.index('B_%s_%s'%(b,q))]=np.c_[R,p-R@p]
    Mv=np.einsum('vb,bij->vij',W,M); return np.einsum('vij,vj->vi',Mv[:,:,:3],Bp)+Mv[:,:,3]
if __name__=='__main__':
    P,Bp,W,names,arm,T=rig(); np.savez(S+'/rig.npz',P=P,B=Bp,W=W,names=names,arm=arm,c=c)
    print(Bp.min(0),Bp.max(0))
    ff=f[:,::-1]; pc=np.random.RandomState(4).uniform(60,240,(len(names),3)); vc=W@pc
    t=[view(Bp,ff,a,900,h_,c=(0,93,0),h=190,vcol=x,front=-1) for a,h_,x in((0,900,vc),(np.pi/2,300,vc),(np.pi,900,c))]
    Image.fromarray(np.concatenate(t,1)).save(S+'/rig.png')
