import cv2, numpy as np
def idbuf(X,Y,Z,F,H,W):
    """painter id buffer; Z larger = nearer"""
    o=np.argsort(Z[F].mean(1)); img=np.zeros((H,W,3),np.uint8)
    q=np.round(np.stack([X,Y],1)*16-8).astype(np.int32)
    for t in o:
        i=int(t)+1; cv2.fillConvexPoly(img,q[F[t]],(i&255,i>>8&255,i>>16),cv2.LINE_8,4)
    return img[...,0].astype(int)+(img[...,1].astype(int)<<8)+(img[...,2].astype(int)<<16)-1
def bary(X,Y,F,idb):
    ys,xs=np.where(idb>=0); t=F[idb[ys,xs]]; a,b,c=t.T; px,py=xs+.5,ys+.5
    D=(Y[b]-Y[c])*(X[a]-X[c])+(X[c]-X[b])*(Y[a]-Y[c]); D=np.where(abs(D)<1e-9,1e-9,D)
    l0=((Y[b]-Y[c])*(px-X[c])+(X[c]-X[b])*(py-Y[c]))/D; l1=((Y[c]-Y[a])*(px-X[c])+(X[a]-X[c])*(py-Y[c]))/D
    L=np.clip(np.stack([l0,l1,1-l0-l1],1),0,1); L/=L.sum(1,keepdims=True)
    return ys,xs,t,L
def vnormals(v,F):
    n=np.cross(v[F[:,1]]-v[F[:,0]],v[F[:,2]]-v[F[:,0]]); r=np.zeros_like(v)
    for k in range(3): np.add.at(r,F[:,k],n)
    return r/np.maximum(np.linalg.norm(r,axis=1,keepdims=True),1e-12)
def view(v,F,yaw=0,H=900,W=600,c=None,h=1.0,col=None,uv=None,tex=None,N=None,ss=1,bg=70,vcol=None,front=1):
    """v: right-handed-looking view, front=+z (front=1) or -z (-1). h = world height shown, c = centre"""
    H*=ss;W*=ss; k=H/h; c=np.array([0,h/2,0]) if c is None else np.asarray(c,float)
    p=v-c; s,co=np.sin(yaw),np.cos(yaw); x=p[:,0]*co+p[:,2]*front*s; z=-p[:,0]*s+p[:,2]*front*co
    X=W/2+x*k; Y=H/2-p[:,1]*k; idb=idbuf(X,Y,z,F,H,W); ys,xs,t,L=bary(X,Y,F,idb)
    if N is None: N=vnormals(v,F)
    n=(N[t]*L[...,None]).sum(1); nz=-n[:,0]*s+n[:,2]*front*co; nx=n[:,0]*co+n[:,2]*front*s
    sh=.55+.5*np.clip(abs(nz)*.8+.35*nx+.3*n[:,1],0,1)
    if tex is not None:
        q=(uv[t]*L[...,None]).sum(1); th,tw=tex.shape[:2]
        b=tex[np.clip((q[:,1]*th).astype(int),0,th-1),np.clip((q[:,0]*tw).astype(int),0,tw-1),:3].astype(float)
    elif vcol is not None: b=(vcol[t]*L[...,None]).sum(1)
    elif col is not None: b=col[idb[ys,xs]].astype(float)
    else: b=np.full((len(ys),3),200.)
    img=np.full((H,W,3),bg,np.uint8); img[ys,xs]=np.clip(b*sh[:,None],0,255)
    if ss>1: img=cv2.resize(img,(W//ss,H//ss),interpolation=cv2.INTER_AREA)
    return img
