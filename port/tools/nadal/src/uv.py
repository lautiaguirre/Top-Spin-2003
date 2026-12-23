from cut import *
# parts and their unwrap: cylinder around an axis (u = angle, seam at the back/inside) in the FIGURE pose
N0=1024
def parts(P2,F2,arm2,c2):
    y=P2[F2][:,:,1].mean(1)/K; x=P2[F2][:,:,0].mean(1)/K; a=arm2[F2]; am=np.where((a==-1).sum(1)>=2,-1,np.where((a==1).sum(1)>=2,1,0))
    cc=c2[F2].mean(1); r,g,b=cc.T; z=-P2[F2][:,:,2].mean(1)/K
    p=np.full(len(F2),-1)
    p[am==-1]=0; p[am==1]=1
    t=(am==0)
    # shirt / shorts split at the hem: the shirt hangs outside -> by colour near the hem
    white=(np.minimum(np.minimum(r,g),b)>95)&(g<b*1.25)
    sh=t&(y<.862)&((y>.545)|((y>.505)&(g>b*1.3)))
    p[t&sh]=2; low=t&~sh&(y<=.56)
    p[low&(x<-.002)]=3; p[low&(x>=-.002)]=4
    p[low&(y<.082)&(x<0)]=5; p[low&(y<.082)&(x>=0)]=6
    p[t&~sh&(y>.56)]=7
    nk=t&(y>.80)&(y<.862)&(abs(x)<.062)&~((g>r*1.02)|(cc.max(1)<45)); p[nk]=7
    return p
# atlas rectangles (u0,v0,u1,v1) in pixels of a 1024 atlas
R={7:(0,0,512,400),2:(512,0,1024,420),0:(0,404,256,800),1:(256,404,512,800),3:(512,424,768,900),4:(768,424,1024,900),5:(0,804,256,1024),6:(256,804,512,1024)}
def axis(p,pts):
    """centre (x,z) as a function of the along coordinate"""
    if p==0 or p==1:
        s=-1 if p==0 else 1; a=[flip(J[j][s]) for j in('sh','el','wr')]; return np.array([a[0]+(a[0]-a[1])*.6,*a,a[2]+(a[2]-a[1])*1.0])
    lo,hi=pts[:,1].min(),pts[:,1].max(); ys=np.linspace(lo,hi,9); o=[]
    for y0 in ys:
        q=pts[abs(pts[:,1]-y0)<(hi-lo)/12]; o.append([(q[:,0].min()+q[:,0].max())/2,y0,(q[:,2].min()+q[:,2].max())/2])
    o=np.array(o)
    if p in(5,6): o[:,0]=o[:,0].mean(); o[:,2]=(pts[:,2].min()+pts[:,2].max())/2+0
    if p==7: o[:,0]=0; o[:,2]=2.0
    return o
def unwrap(P2,F2,prt):
    """per-corner uv in atlas pixels"""
    UV=np.zeros((len(F2),3,2)); info={}
    for p in range(8):
        k=np.where(prt==p)[0]; pts=P2[F2[k]].reshape(-1,3); ax=axis(p,pts); ys=ax[::-1,1] if ax[0,1]>ax[-1,1] else ax[:,1]
        A_=ax[np.argsort(ax[:,1])]; cx=np.interp(pts[:,1],A_[:,1],A_[:,0]); cz=np.interp(pts[:,1],A_[:,1],A_[:,2])
        dx,dz=pts[:,0]-cx,-(pts[:,2]-cz)
        if p in(5,6): dz=dz*.45      # shoes: long boxes
        th=np.arctan2(dx,dz)/(2*np.pi)+.5             # .5 = front, 0/1 = back seam
        lo,hi=pts[:,1].min(),pts[:,1].max(); vv=(hi-pts[:,1])/(hi-lo)
        if p in(5,6):                                  # sole / top: also use the radius
            pass
        th=th.reshape(-1,3); m=th.max(1)-th.min(1)>.5; th[m]=np.where(th[m]<.5,th[m]+1,th[m])
        th=np.minimum(th,1.11); x0,y0,x1,y1=R[p]; mg=6; w=(x1-x0-2*mg)/1.12
        # 12% wrap margin on the right for the seam triangles
        UV[k,:,0]=x0+mg+th*w; UV[k,:,1]=y0+mg+vv.reshape(-1,3)*(y1-y0-2*mg)
        over=UV[k,:,0].max(1)-(x1-2); info[p]=(len(k),round(float(over.max()),1))
    return UV,info
def srgb_sample(pts,n,head=None):
    """colour of a surface point from the two pictures, blended by the normal"""
    p=pts*[1,1,-1]/K; a=np.clip(samp('front',p,3),0,255); b=np.clip(samp('back',p,3),0,255); w=np.clip(.5+n[:,2]*-1*2.2,0,1)[:,None]
    if head is not None:      # headband and hair: front picture only in front of the ears (no smeared band on the sides)
        up=sm((p[:,1]-.90)/.015)*head; w=w*(1-up[:,None])+up[:,None]*sm((p[:,2]+.03)/.022)[:,None]
    return a*w+b*(1-w)
def bake(P2,F2,UV,prt,Nv):
    img=np.zeros((N0,N0,3)); cov=np.zeros((N0,N0),bool); pid=np.full((N0,N0),-1)
    X=UV[...,0].ravel();Y=UV[...,1].ravel();Fi=np.arange(len(F2)*3).reshape(-1,3)
    g=np.zeros(len(X)); idx=F2.ravel()
    # outermost surface wins where the unwrap folds
    cen=np.zeros(len(F2))
    for p in range(8):
        k=prt==p; q=P2[F2[k]].mean(1); cen[k]=np.hypot(q[:,0]-np.median(q[:,0]),q[:,2]-np.median(q[:,2]))
    idb=idbuf(X,Y,np.repeat(cen,3),Fi,N0,N0); ys,xs,t,L=bary(X,Y,Fi,idb)
    pt=(P2[idx[t]]*L[...,None]).sum(1); n=(Nv[idx[t]]*L[...,None]).sum(1); n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-9)
    img[ys,xs]=srgb_sample(pt,n,(prt[idb[ys,xs]]==7).astype(float)); cov[ys,xs]=True; pid[ys,xs]=prt[idb[ys,xs]]
    pos=np.zeros((N0,N0,3)); pos[ys,xs]=pt; nr=np.zeros((N0,N0,3)); nr[ys,xs]=n
    return img,cov,pid,pos,nr
def dilate(img,cov):
    i=nd.distance_transform_edt(~cov,return_distances=False,return_indices=True); return img[i[0],i[1]]
def build(verbose=False):
    P,Bp,W,names,arm,T=rig(); P2,B2,W2,F2=cut(P,Bp,W,arm,verbose); F2=F2[:,::-1].copy()   # z flip -> winding
    ex=len(P2)-len(P); arm2=np.r_[arm,np.where(np.isin(W2[len(P):].argmax(1),[names.index('B_bras_D'),names.index('B_avant_bras_D')]),-1,np.where(np.isin(W2[len(P):].argmax(1),[names.index('B_bras_G'),names.index('B_avant_bras_G')]),1,0))]
    c2=np.concatenate([c,srgb_sample(P2[len(P):],np.tile([0,0,-1.],(ex,1)))])
    prt=parts(P2,F2,arm2,c2); return dict(P=P2,B=B2,W=W2,F=F2,arm=arm2,names=names,prt=prt)
if __name__=='__main__':
    m=build(); UV,info=unwrap(m['P'],m['F'],m['prt']); print(info)
    Nv=-vnormals(m['P'],m['F']) ; print('normal sign',np.mean((Nv*(m['P']-m['P'].mean(0))).sum(1)>0))
    if np.mean((Nv*(m['P']-m['P'].mean(0))).sum(1)>0)<.5: Nv=-Nv
    img,cov,pid,pos,nr=bake(m['P'],m['F'],UV,m['prt'],Nv); tex=dilate(img,cov)
    Image.fromarray(tex.astype(np.uint8)).save(S+'/atlas0.png'); np.savez(S+'/bake.npz',img=img,cov=cov,pid=pid,pos=pos,nr=nr,UV=UV,Nv=Nv,**{k:np.array(x) for k,x in m.items()})
    pc=np.array([(230,60,60),(60,60,230),(60,200,60),(230,230,60),(60,230,230),(230,60,230),(255,140,0),(240,240,240)],float)
    Fi=np.arange(len(m['F'])*3).reshape(-1,3); vv=m['P'][m['F']].reshape(-1,3); nn=Nv[m['F']].reshape(-1,3); uv=UV.reshape(-1,2)/N0
    a=[view(vv,Fi,0,900,330,c=(0,92,0),h=188,col=pc[m['prt']],N=nn,front=-1)]+[view(vv,Fi,q,900,330,c=(0,92,0),h=188,uv=uv,tex=tex,N=nn,front=-1,ss=2) for q in(0,np.pi/2,np.pi,-np.pi/2,.8)]
    Image.fromarray(np.concatenate(a,1)).save(S+'/tex.png')
