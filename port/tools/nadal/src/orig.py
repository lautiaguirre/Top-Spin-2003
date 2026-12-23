# loader of original models: every object with its real texture, rigid (0x79) pieces put on their bone
import sys,struct; S=sys.argv[1]; sys.path[:0]=[S+'/work','port/tools/federer','port/tools']
from rig import *
import preview
from tex import read_texpak,decode_level
def figb():
    f_=open(S+'/Men.fig','rb').read(); n=struct.unpack_from('<I',f_,4)[0]; st=8+n*44; o={}
    for k in range(n):
        r=struct.unpack_from('<10fI',f_,8+44*k); nm=f_[st+r[10]:].split(b'\0')[0].decode('latin1'); x,y,z,w=np.array(r[6:10])/np.linalg.norm(r[6:10])
        o[nm]=(np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]]),np.array(r[:3]))
    return o
FB=figb()
def objs(ooo,tex):
    o_=read_ooo(open(ooo,'rb').read()); te={e['hash']:e for e in read_texpak(open(tex,'rb').read()) if e['bpp']}; res=[]
    for o in o_['objs']:
        nm=o['mesh']['name'].decode('latin1'); tb=[a for a,_ in o['mesh']['tex'] if a in te]
        P=[];N=[];U=[];F=[];H=[];b0=0
        pr=preview.triangles(o)
        bases=np.cumsum([0]+[c for _,c,_ in o['vb']])
        used={}
        for p,n,u,t,h in pr:
            # which buffer
            for k,(f_,c,d) in enumerate(o['vb']):
                if c==len(p) and np.frombuffer(d[:12],np.float32).tolist()==p[0].tolist(): break
            F.append(t.astype(int)+bases[k]); H+= [h]*len(t)
        for f_,c,d in o['vb']:
            a=np.frombuffer(d,np.float32).reshape(c,-1); P.append(a[:,:3]);N.append(a[:,3:6]);U.append(a[:,6:8])
        P,N,U=map(np.concatenate,(P,N,U)); I=None
        if o['kind']==0x9b and all(f_ in(0xe,0xf,0x10) for f_,_,_ in o['vb']): I=decode(o)[3]
        else: I=[[(nm,1.)]]*len(P)
        F=np.concatenate(F) if F else np.zeros((0,3),int)
        big=max(tb,key=lambda a:te[a]['w']*te[a]['h']) if tb else None
        res.append(dict(name=nm,kind=o['kind'],P=P.astype(float),N=N.astype(float),U=U.astype(float),F=F,I=I,H=H,tex=big,o=o))
    return res,te
def dec(e): return decode_level(e['data'],e['w'],e['h'],e['bpp'])
def show(L,te,yaw,H,W_,c,h,skip=(),over={}):
    """painter: atlas of all textures side by side"""
    ks=sorted({o['tex'] for o in L if o['tex']}); T={k:over.get(k,dec(te[k]) if k in te else None) for k in ks}; hh=max(t.shape[0] for t in T.values()); xo={};x=0
    for k in ks: xo[k]=x;x+=T[k].shape[1]
    big=np.zeros((hh,x,4),np.uint8)
    for k in ks: t=T[k]; big[:t.shape[0],xo[k]:xo[k]+t.shape[1],:t.shape[2]]=t
    big[...,3]=255
    V=[];N=[];U=[];F=[];off=0
    for o in L:
        if o['tex'] is None or any(s in o['name'] for s in skip): continue
        t=T[o['tex']]; u=np.stack([(o['U'][:,0]%1.0001*t.shape[1]+xo[o['tex']])/x,o['U'][:,1]%1.0001*t.shape[0]/hh],1)
        V.append(o['P']);N.append(o['N']);U.append(u);F.append(o['F']+off);off+=len(o['P'])
    V,N,U,F=map(np.concatenate,(V,N,U,F)); return view(V.astype(np.float32),F,yaw,H,W_,c=c,h=h,uv=U,tex=big,N=N,front=-1,ss=2)
if __name__=='__main__':
    from pak import Pak
    for nm in sys.argv[3:]:
        d=S+'/x/'+nm
        if not os.path.exists(d+'/Tex.pak'):
            Q=Pak(open('game/Media/Wads/Players/%s.wad'%nm,'rb'),0); os.makedirs(d,exist_ok=True)
            for q in('PlayerLod00.ooo','Tex.pak'): open(d+'/'+q,'wb').write(Q.data(Q.find(q)[1]))
        try: L,te=objs(d+'/PlayerLod00.ooo',d+'/Tex.pak'); Image.fromarray(np.concatenate([show(L,te,a,360,280,(0,166,0),40) for a in(0,.9,2.5)],0)).save(S+'/o_%s.png'%nm)
        except Exception as e: print(nm,repr(e)[:200])
