from rig import *
import preview
from tex import read_texpak,decode_level
def loadm(path,tex):
    o_=read_ooo(open(path,'rb').read()); tx={e['hash']:decode_level(e['data'],e['w'],e['h'],e['bpp']) for e in read_texpak(open(tex,'rb').read()) if e['bpp']}
    # one combined atlas
    ks=list(tx); H=max(t.shape[0] for t in tx.values()); xo={};x=0
    for k in ks: xo[k]=x; x+=tx[k].shape[1]
    big=np.zeros((H,x,4),np.uint8)
    for k in ks: t=tx[k]; big[:t.shape[0],xo[k]:xo[k]+t.shape[1]]=t
    V=[];Nn=[];U=[];F_=[];I=[];off=0
    for o in o_['objs']:
        if o['kind']!=0x9b: continue
        P,n,u,i=decode(o); tb=0
        th=[a for a,_ in o['mesh']['tex'] if a!=0x1892b110][0]; t=tx[th]
        uv=np.stack([(u[:,0]%1.0001*t.shape[1]+xo[th])/x,u[:,1]%1.0001*t.shape[0]/H],1)
        for (p_,_,_,tri,_),(_,cnt,_) in zip(preview.triangles(o),o['vb']): F_.append(tri.astype(int)+off+tb); tb+=cnt
        V.append(P);Nn.append(n);U.append(uv);I+=i;off+=len(P)
    return np.concatenate(V),np.concatenate(Nn),np.concatenate(U),np.concatenate(F_),I,big
def bend(V,I,M):
    out=np.zeros_like(V)
    for k,(p,i) in enumerate(zip(V,I)):
        for b,w in i:
            m=M.get(b); out[k]+=w*(p if m is None else m[0]@p+m[1])
    return out
if __name__=='__main__':
    V,n,U,F_,I,big=loadm(S+'/out/PlayerLod00.ooo',S+'/out/Tex.pak'); print(V.min(0),V.max(0),len(V),len(F_))
    kw=dict(uv=U,tex=big,N=n,front=-1,ss=2)
    a=[view(V,F_,q,620,800,c=(0,92,0),h=186*620/620,**kw) for q in(0,np.pi)]
    b=[view(V,F_,q,620,400,c=(0,170,0),h=42,**kw) for q in(0,.7,np.pi/2,np.pi)]
    h=[view(V,F_,q,620,400,c=(-82,151,5) if q<2 else(-82,151,5),h=42,**kw) for q in(0,np.pi)]
    Image.fromarray(np.concatenate(a+h[:1],1)).save(S+'/chk1.png'); Image.fromarray(np.concatenate(b+h[1:],1)).save(S+'/chk2.png')
