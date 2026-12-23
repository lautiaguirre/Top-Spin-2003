import sys,os,site
sys.path.append(site.getusersitepackages()); sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import numpy as np, glob
from PIL import Image
from fbx import parse
S=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def load():
    _,ns=parse(open(glob.glob(S+'/rafa/fbx/*.fbx')[0],'rb').read())
    g=[c for n in ns if n[0]=='Objects' for c in n[2] if c[0]=='Geometry'][0]
    get=lambda k:[c for c in g[2] if c[0]==k][0][1][0]
    V=np.array(get('Vertices')).reshape(-1,3); I=np.array(get('PolygonVertexIndex'))
    assert (I[2::3]<0).all(); I[2::3]=~I[2::3]; F=I.reshape(-1,3)
    return np.stack([V[:,0],V[:,2],-V[:,1]],1),F     # Rx(-90): (x,y,z)->(x,z,-y)
def comps(F,n):
    import scipy.sparse as sp, scipy.sparse.csgraph as cg
    a=sp.coo_matrix((np.ones(len(F)*2),(np.r_[F[:,0],F[:,1]],np.r_[F[:,1],F[:,2]])),(n,n))
    return cg.connected_components(a,False)
def render(V,F,yaw=0,H=900,W=700,col=None,box=None,shade=True):
    c,s=np.cos(yaw),np.sin(yaw)
    P=np.stack([V[:,0]*c+V[:,2]*s,V[:,1],-V[:,0]*s+V[:,2]*c],1)
    lo,hi=(P.min(0),P.max(0)) if box is None else box
    k=min((W-20)/(hi[0]-lo[0]),(H-20)/(hi[1]-lo[1])); cx=(lo[0]+hi[0])/2
    X=W/2+(P[:,0]-cx)*k; Y=H-10-(P[:,1]-lo[1])*k; Z=P[:,2]
    img=np.full((H,W,3),60,np.uint8); zb=np.full((H,W),-1e9); idb=np.full((H,W),-1)
    for t,(a,b,d) in enumerate(F):
        xs=X[[a,b,d]];ys=Y[[a,b,d]]
        x0,x1=max(0,int(xs.min())),min(W-1,int(xs.max())+1);y0,y1=max(0,int(ys.min())),min(H-1,int(ys.max())+1)
        if x1<x0 or y1<y0: continue
        gx,gy=np.meshgrid(np.arange(x0,x1+1)+.5,np.arange(y0,y1+1)+.5)
        D=(ys[1]-ys[2])*(xs[0]-xs[2])+(xs[2]-xs[1])*(ys[0]-ys[2])
        if abs(D)<1e-9: continue
        l0=((ys[1]-ys[2])*(gx-xs[2])+(xs[2]-xs[1])*(gy-ys[2]))/D
        l1=((ys[2]-ys[0])*(gx-xs[2])+(xs[0]-xs[2])*(gy-ys[2]))/D; l2=1-l0-l1
        z=l0*Z[a]+l1*Z[b]+l2*Z[d]; sub=zb[y0:y1+1,x0:x1+1]
        ok=(l0>=0)&(l1>=0)&(l2>=0)&(z>sub)
        if not ok.any(): continue
        n=np.cross(P[b]-P[a],P[d]-P[a]); n/=max(np.linalg.norm(n),1e-12)
        sh=(.35+.65*abs(n@np.array([.4,.4,.82]))) if shade else 1
        base=np.array([200,200,200]) if col is None else col[t]
        sub[ok]=z[ok]; img[y0:y1+1,x0:x1+1][ok]=np.clip(base*sh,0,255); idb[y0:y1+1,x0:x1+1][ok]=t
    return img,idb
