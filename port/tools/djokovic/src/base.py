# Shared loaders for the Djokovic scripts (run from the project folder; sys.argv[1] = work folder S).
# S/x/<player>/ : unpacked player wads;  S/Men.fig : men's skeleton;  the user's model and picture are read from Djoko\.
import io, os, site, struct, sys, zipfile
V26='2026' in sys.argv[2:]                          # "Djoko 2026": same player, other clothes (output in S/out26)
S=sys.argv[1]; OUT=S+('/out26' if V26 else '/out'); HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.append(site.getusersitepackages())
sys.path[:0]=[HERE,os.path.join(HERE,'..','..','nadal','src'),os.path.join(HERE,'..','..','federer'),os.path.join(HERE,'..','..')]
import numpy as np, cv2, scipy.ndimage as nd
from PIL import Image
from fast import view,vnormals
from fbx import parse
from ooo import read_ooo,write_ooo,STRIDE
from convert import read_fig,crc
from pak import Pak
import preview
from tex import read_texpak,write_texpak,decode_level
fig=read_fig(S+'/Men.fig'); hm={crc(n):n for n in fig}
def sm(x): x=np.clip(x,0,1); return x*x*(3-2*x)
def unpack(nm,files=('PlayerLod00.ooo','PlayerLod01.ooo','Tex.pak')):
    d=S+'/x/'+nm; os.makedirs(d,exist_ok=True)
    if not all(os.path.exists(d+'/'+f) for f in files):
        with open('game/Media/Wads/Players/%s.wad'%nm,'rb') as fh:
            Q=Pak(fh,0)
            for f in files: open(d+'/'+f,'wb').write(Q.data(Q.find(f)[1]))
    return d
def model(path='Djoko/Djoko 3D.zip'):
    """The file holds two bodies (front and back view side by side): the one that faces forward, height 1, feet at 0, front = +z."""
    z=zipfile.ZipFile(path); _,ns=parse(z.read(next(n for n in z.namelist() if n.endswith('.fbx'))))
    g=[c for n in ns if n[0]=='Objects' for c in n[2] if c[0]=='Geometry'][0]; get=lambda k:[c for c in g[2] if c[0]==k][0][1][0]
    V=np.array(get('Vertices')).reshape(-1,3); I=np.array(get('PolygonVertexIndex')); assert (I[2::3]<0).all(); I[2::3]=~I[2::3]; F=I.reshape(-1,3); v=np.stack([V[:,0],V[:,2],-V[:,1]],1)
    k=v[:,0]<0; assert (k[F].all(1)|~k[F].any(1)).all(); F=(np.cumsum(k)-1)[F[k[F].all(1)]]; v=v[k]; v[:,1]-=v[:,1].min(); v/=v[:,1].max()
    v[:,0]-=(v[:,0].max()+v[:,0].min())/2; v[:,2]-=(v[:,2].max()+v[:,2].min())/2; return v,F
def decode(o):
    """bones and weights of every vertex of a skinned object"""
    I=[]; pal=[hm.get(struct.unpack_from('<I',x)[0]) for x in o['7e']]
    for fmt,cnt,data in o['vb']:
        nw={0xe:2,0xf:3,0x10:4}[fmt]; st=STRIDE[fmt]
        for k in range(cnt):
            w=list(struct.unpack_from('<%df'%(nw-1),data,st*k+32)); w.append(1-sum(w)); ix=struct.unpack_from('<%dH'%nw,data,st*k+32+4*(nw-1)); I.append([(pal[i],a) for i,a in zip(ix,w) if a>1e-3])
    return I
def objs(ooo,tex):
    o_=read_ooo(open(ooo,'rb').read()); te={e['hash']:e for e in read_texpak(open(tex,'rb').read()) if e['bpp']}; res=[]
    for o in o_['objs']:
        nm=o['mesh']['name'].decode('latin1'); tb=[a for a,_ in o['mesh']['tex'] if a in te]; P=[];N=[];U=[];F=[]; bases=np.cumsum([0]+[c for _,c,_ in o['vb']])
        for p,n,u,t,h in preview.triangles(o):
            for k,(f_,c,d) in enumerate(o['vb']):
                if c==len(p) and np.frombuffer(d[:12],np.float32).tolist()==p[0].tolist(): break
            F.append(t.astype(int)+bases[k])
        for f_,c,d in o['vb']: a=np.frombuffer(d,np.float32).reshape(c,-1); P.append(a[:,:3]);N.append(a[:,3:6]);U.append(a[:,6:8])
        P,N,U=[np.concatenate(q).astype(float) for q in(P,N,U)]; skin=o['kind']==0x9b and all(f_ in(0xe,0xf,0x10) for f_,_,_ in o['vb'])
        res.append(dict(name=nm,kind=o['kind'],P=P,N=N,U=U,F=np.concatenate(F) if F else np.zeros((0,3),int),I=decode(o) if skin else [[(nm,1.)]]*len(P),tex=max(tb,key=lambda a:te[a]['w']*te[a]['h']) if tb else None,o=o))
    return res,te
def dec(e): return decode_level(e['data'],e['w'],e['h'],e['bpp'])
def show(L,te,yaw,H,W_,c,h,ss=2,bg=70):
    ks=sorted({o['tex'] for o in L if o['tex']}); T={k:dec(te[k]) for k in ks}; hh=max(t.shape[0] for t in T.values()); xo={};x=0
    for k in ks: xo[k]=x;x+=T[k].shape[1]
    big=np.zeros((hh,x,4),np.uint8)
    for k in ks: t=T[k]; big[:t.shape[0],xo[k]:xo[k]+t.shape[1]]=t
    V=[];N=[];U=[];F=[];off=0
    for o in L:
        if o['tex'] is None: continue
        t=T[o['tex']]; V.append(o['P']);N.append(o['N']);U.append(np.stack([(o['U'][:,0]%1.0001*t.shape[1]+xo[o['tex']])/x,o['U'][:,1]%1.0001*t.shape[0]/hh],1));F.append(o['F']+off);off+=len(o['P'])
    V,N,U,F=map(np.concatenate,(V,N,U,F)); return view(V.astype(np.float32),F,yaw,H,W_,c=c,h=h,uv=U,tex=big,N=N,front=-1,ss=ss,bg=bg)
