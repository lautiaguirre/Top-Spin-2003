from load import *; from fast import *
import scipy.sparse as sp, scipy.sparse.csgraph as cg, scipy.ndimage as nd
d=np.load(S+'/fig0.npz'); v,f=d['v'],d['f']; al=np.load(S+'/align.npz')
A=np.asarray(Image.open("Rafa/Rafa imagen.webp").convert('RGBA'))[...,:3]
# colour bleed: fill outside (and 2 px inside) the figure with the nearest inner colour
def bleed(m,k=2):
    mm=nd.binary_erosion(nd.binary_opening(m,iterations=1),iterations=k); i=nd.distance_transform_edt(~mm,return_distances=False,return_indices=True)
    return A[i[0],i[1]]
B={'front':bleed(al['mf']),'back':bleed(al['mb'])}
def samp(side,p,order=1):
    x=al[side]; s=1 if side=='front' else -1
    X=x[0]+x[1]*p[:,0]*s-.5; Y=x[2]-x[3]*p[:,1]-.5
    return np.stack([nd.map_coordinates(B[side][...,k].astype(float),[Y,X],order=order,mode='nearest') for k in range(3)],1)
n=vnormals(v,f); c=np.where(n[:,2:]>0,samp('front',v),samp('back',v))
r,g,b=c.T; mx=c.max(1); mn=c.min(1)
green=(g>r*1.08)&(g>b*1.25); black=mx<55
shirt=((green|black)&(v[:,1]>.51)&(v[:,1]<.86)); 
E=np.unique(np.sort(np.concatenate([f[:,[0,1]],f[:,[1,2]],f[:,[2,0]]]),1),axis=0)
def flood(mask,seed):
    k=mask[E[:,0]]&mask[E[:,1]]; e=E[k]; g=sp.coo_matrix((np.ones(len(e)),(e[:,0],e[:,1])),(len(v),)*2)
    _,l=cg.connected_components(g,False); return (l==l[seed])&mask
if __name__=='__main__':
    print('verts',len(v),'edges',len(E),'shirt',shirt.sum())
    arm=np.zeros(len(v),int)
    for s,j in((-1,(-.137,.655,-.048)),(1,(.133,.655,-.048))):
        seed=np.argmin(np.linalg.norm(v-j,axis=1)+~(~shirt)*9); m=flood(~shirt,seed)
        print(s,m.sum(),v[m].min(0).round(3),v[m].max(0).round(3)); arm[m]=s
    col=np.full((len(v),3),190.); col[shirt]=(60,170,60); col[arm==-1]=(230,90,90); col[arm==1]=(90,90,230)
    ims=[view(v,f,a,900,380,c=(0,.5,0),h=1.03,vcol=col) for a in(0,np.pi,-np.pi/2,np.pi/2)]+[view(v,f,0,900,380,c=(0,.5,0),h=1.03,vcol=c)]
    Image.fromarray(np.concatenate(ims,1)).save(S+'/seg.png')
