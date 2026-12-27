# Software renderer for the PLAYER SELECT portraits: posed model, depth buffer, soft key light with shadows, ambient occlusion, rim light.
import cv2, numpy as np
nrm=lambda v:v/np.maximum(np.linalg.norm(v,axis=-1,keepdims=True),1e-9)
def zbuffer(X,Y,Z,F,H,W,alpha=None):
    """Z larger = nearer. alpha(tri, bary) -> bool: texel is opaque. Returns triangle id (-1 = none) and barycentrics."""
    zb=np.full((H,W),-1e9); idb=np.full((H,W),-1,int); L=np.zeros((H,W,3),np.float32); x,y,z=X[F],Y[F],Z[F]
    for t in range(len(F)):
        a,b,c=x[t]; d,e,f=y[t]; x0,x1,y0,y1=max(int(min(a,b,c)-.5),0),min(int(max(a,b,c)+1.5),W),max(int(min(d,e,f)-.5),0),min(int(max(d,e,f)+1.5),H)
        if x0>=x1 or y0>=y1: continue
        D=(e-f)*(a-c)+(c-b)*(d-f)
        if abs(D)<1e-9: continue
        px=np.arange(x0,x1)+.5; py=(np.arange(y0,y1)+.5)[:,None]; l0=((e-f)*(px-c)+(c-b)*(py-f))/D; l1=((f-d)*(px-c)+(a-c)*(py-f))/D; l2=1-l0-l1
        m=(l0>=-1e-6)&(l1>=-1e-6)&(l2>=-1e-6)
        if not m.any(): continue
        zz=l0*z[t,0]+l1*z[t,1]+l2*z[t,2]; m&=zz>zb[y0:y1,x0:x1]
        if alpha is not None and m.any(): r,q=np.where(m); m[r,q]=alpha(t,np.stack([l0[r,q],l1[r,q],l2[r,q]],1))
        if m.any(): zb[y0:y1,x0:x1][m]=zz[m]; idb[y0:y1,x0:x1][m]=t; L[y0:y1,x0:x1][m]=np.stack([l0,l1,l2],-1)[m]
    return idb,L,zb
def lightmap(V,F,d,n=700):
    """depth of the scene seen from direction d (painter's order: fast)"""
    d=nrm(np.asarray(d,float)); u=nrm(np.cross(d,[0,1,.013])); w=np.cross(u,d); X,Y,Z=V@u,V@w,V@d; lo=np.array([X.min(),Y.min()])-2; k=(n-4)/max(np.ptp(X)+4,np.ptp(Y)+4); q=np.round(np.stack([(X-lo[0])*k,(Y-lo[1])*k],1)*16).astype(np.int32)
    z=Z[F]; ib=np.zeros((n,n),np.float32); G=(np.stack([X-lo[0],Y-lo[1]],1)*k)[F]
    for t in np.argsort(z.mean(1)): cv2.fillConvexPoly(ib,q[F[t]],float(t+1),cv2.LINE_8,4)
    e1,e2=G[:,1]-G[:,0],G[:,2]-G[:,0]; D=e1[:,0]*e2[:,1]-e1[:,1]*e2[:,0]; D=np.where(abs(D)<1e-6,1e9,D); z1,z2=z[:,1]-z[:,0],z[:,2]-z[:,0]; gx=(z1*e2[:,1]-z2*e1[:,1])/D; gy=(z2*e1[:,0]-z1*e2[:,0])/D
    im=np.full((n,n),-1e9,np.float32); ys,xs=np.where(ib>0); t=ib[ys,xs].astype(int)-1; im[ys,xs]=np.clip(z[t,0]+gx[t]*(xs-G[t,0,0])+gy[t]*(ys-G[t,0,1]),z[t].min(1),z[t].max(1))
    def lit(P,bias=1.2,r=0):
        x=((P@u-lo[0])*k).astype(int); y=((P@w-lo[1])*k).astype(int); zz=P@d+bias; s=np.zeros(len(P)); c=0
        for i in range(-r,r+1):
            for j in range(-r,r+1): s+=im[np.clip(y+i*2,0,n-1),np.clip(x+j*2,0,n-1)]<=zz; c+=1
        return s/c
    return lit
def sphere(n):
    i=np.arange(n)+.5; y=1-2*i/n; a=np.pi*(1+5**.5)*i; r=np.sqrt(1-y*y); return np.stack([r*np.cos(a),y,r*np.sin(a)],1)
def bilinear(tex,uv):
    h,w=tex.shape[:2]; x=uv[:,0]%1*w-.5; y=uv[:,1]%1*h-.5; x0=np.floor(x).astype(int); y0=np.floor(y).astype(int); a=(x-x0)[:,None]; b=(y-y0)[:,None]; g=lambda i,j:tex[j%h,i%w].astype(float)
    return (g(x0,y0)*(1-a)+g(x0+1,y0)*a)*(1-b)+(g(x0,y0+1)*(1-a)+g(x0+1,y0+1)*a)*b
def render(O,size,c,h,ss=4,key=(-.55,.62,-.75),rim=(.8,.35,.75),amb=.50,keyi=.92,rimi=.35,ndir=72,shadow=None):
    """O: objects dict(P,N,U,F,tex=image HxWx4,cut=alpha test,spec=strength). Front = -z, +x = right of the picture. Returns RGBA."""
    n=size*ss; k=n/h; V=np.concatenate([o['P'] for o in O]); N=nrm(np.concatenate([o['N'] for o in O])); U=np.concatenate([o['U'] for o in O]); off=np.cumsum([0]+[len(o['P']) for o in O]); F=np.concatenate([o['F']+q for o,q in zip(O,off)]); own=np.concatenate([np.full(len(o['F']),i) for i,o in enumerate(O)])
    cut=np.array([o.get('cut',False) for o in O])
    def alpha(t,L):
        o=O[own[t]]
        return bilinear(o['tex'][...,3:],L@U[F[t]])[:,0]>110 if o.get('cut') else np.ones(len(L),bool)
    X=n/2+(V[:,0]-c[0])*k; Y=n/2-(V[:,1]-c[1])*k; idb,B,_=zbuffer(X,Y,-V[:,2],F,n,n,alpha); ys,xs=np.where(idb>=0); t=idb[ys,xs]; L=B[ys,xs].astype(float); f=F[t]
    P=(V[f]*L[...,None]).sum(1); Nn=nrm((N[f]*L[...,None]).sum(1)); uv=(U[f]*L[...,None]).sum(1); Nn[Nn[:,2]>0]*=[1,1,-.2]; Nn=nrm(Nn)
    base=np.zeros((len(t),3)); sp=np.zeros(len(t))
    for i,o in enumerate(O):
        m=own[t]==i
        if m.any(): base[m]=bilinear(o['tex'][...,:3],uv[m]); sp[m]=o.get('spec',.05)
    S=F[~cut[own]] if shadow is None else shadow; A=np.zeros(len(t)); wt=np.zeros(len(t)); Q=P+Nn*.5
    for d in sphere(ndir):                                    # ambient occlusion, more light from above
        w=np.clip(Nn@d,0,1)*(.75+.5*d[1])
        if d[1]<-.75: continue
        A+=w*lightmap(V,S,d,420)(Q,.9); wt+=w
    A/=np.maximum(wt,1e-6); key=nrm(np.array(key,float)); K=np.zeros(len(t)); rnd=np.random.RandomState(1)
    for j in range(12): d=nrm(key+rnd.normal(size=3)*.09); K+=lightmap(V,S,d,1100)(Q,.8,1)/12
    nl=np.clip(Nn@key,0,1); r=nrm(np.array(rim,float)); rr=np.clip(Nn@r,0,1)*np.clip(1+Nn[:,2],0,1)**1.5*lightmap(V,S,r,900)(Q,1.,1); hv=nrm(key+[0,0,-1]); s=np.clip(Nn@hv,0,1)**22*K*sp
    lin=(base/255)**2.2; I=(amb*A**1.25)[:,None]*np.array([.93,.98,1.1])+(keyi*nl*K)[:,None]*np.array([1.07,1.,.92])+(rimi*rr)[:,None]*np.array([.95,1.,1.1]); col=lin*I*1.15; col=col*.975+.025*col.mean(1,keepdims=True)+s[:,None]
    col=np.clip(col/(1+.12*col),0,1)**(1/2.2)*255; im=np.zeros((n,n,4),np.float32); im[ys,xs,:3]=col; im[ys,xs,3]=1
    a=cv2.resize(im,(size,size),interpolation=cv2.INTER_AREA); al=a[...,3:]; rgb=a[...,:3]/np.maximum(al,1e-4)
    bl=cv2.GaussianBlur(rgb*al,(0,0),.8)/np.maximum(cv2.GaussianBlur(al,(0,0),.8),1e-3)[...,None] if al.ndim==3 else rgb
    out=al[...,0]<.02; import scipy.ndimage as nd; ix=nd.distance_transform_edt(out,return_distances=False,return_indices=True); rgb=rgb[ix[0],ix[1]]     # colour kept outside the outline: no dark fringe when the game enlarges it
    return np.dstack([np.clip(rgb+.35*(rgb-bl)*(al>.9),0,255),al*255]).round().astype(np.uint8)
