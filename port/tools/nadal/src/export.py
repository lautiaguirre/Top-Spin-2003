from uv import *
from body import build,srgb_sample
import convert as cv, preview
from tex import read_texpak,write_texpak,encode,decode_level
from ooo import write_ooo
import strip; cv.stripify=strip.stripify
TAG='Nadal'; OUTD=S+'/out'; os.makedirs(OUTD,exist_ok=True)
def template():
    f_=smp; by=lambda p:next(o for o in f_['objs'] if o['mesh']['name'].decode('latin1').startswith(p)); return by
def main():
    m=build(); 
    # hands: cut at the end of the wristbands (bind pose), the game's own hands go there
    x=m['B'][:,0]; far=(m['arm']!=0)&(abs(x)>72.6); F0=m['F']; keep=~far[F0].any(1); F1=F0[keep]; prt=m['prt'][keep]
    P,Bp,W=[m['P']],[m['B']],[m['W']]; n0=len(m['P']); add=[];ap=[]
    for l in loops(F1):
        l=np.array(l)
        if len(l)<6 or abs(m['B'][l][:,0]).mean()<60: continue
        P.append(m['P'][l].mean(0)[None]);Bp.append(m['B'][l].mean(0)[None]);w=W[0][l].mean(0);o=np.argsort(-w)[4:];w[o]=0;W.append((w/w.sum())[None])
        print('wrist ring',len(l),'x',m['B'][l][:,0].mean().round(1),'radius',np.linalg.norm(m['B'][l][:,1:]-m['B'][l][:,1:].mean(0),axis=1).mean().round(2),'centre',m['B'][l].mean(0).round(1))
        for a,b in zip(l,np.roll(l,-1)): add.append([a,b,n0]);ap.append(0 if m['B'][l][:,0].mean()<0 else 1)
        n0+=1
    P,Bp,W=map(np.concatenate,(P,Bp,W)); F=np.concatenate([F1,np.array(add)]).astype(int); prt=np.r_[prt,ap]
    UV,info=unwrap(P,F,prt); print(info)
    x0,y0,x1,y1=R[0]; UV[prt==8]=[(x0+x1)/2-12,y0+.42*(y1-y0)]; UV[prt==8]+=np.array([[0,0],[6,0],[0,6]])
    # wristbands: centred on the game's hand and a little wider, so its stump stays inside
    hv={b'_D_':None,b'_G_':None}
    for o in smp['objs']:
        for q in hv:
            if b'MIN'+q in o['mesh']['name']: hv[q]=decode(o)[0]
    isarm=np.zeros(len(P),bool); isarm[F[prt<=1].ravel()]=True
    for q,s in((b'_D_',-1),(b'_G_',1)):
        k=isarm&(Bp[:,0]*s>61); xs_=Bp[k,0]*s; own=Bp[k][:,1:].mean(0); hc=hv[q]; hc=hc[(hc[:,0]*s<74)]; ce=(hc[:,1:].min(0)+hc[:,1:].max(0))/2
        ho=(hc[:,1:].max(0)-hc[:,1:].min(0))/2; b=Bp[k&(Bp[:,0]*s>66)][:,1:]; bo=(b.max(0)-b.min(0))/2; sc=np.maximum((ho+.55)/bo,1.03); print('band',bo.round(2),'hand',ho.round(2),'scale',sc.round(2))
        u=sm((xs_-61)/4)[:,None]; Bp[k,1:]=Bp[k,1:]*(1-u)+u*((Bp[k,1:]-own)*sc+ce)
    def outward(V):
        n=vnormals(V,F); return n if np.mean((n*(V-V.mean(0))).sum(1)>0)>.5 else -n
    Np,Nb=outward(P),outward(Bp)
    kb=prt<8; img,cov,pid,pos,nr=bake(P,F[kb],UV[kb],prt[kb],Np); prt=np.where(prt==8,7,prt)
    # white pixels of the headband tails projected on the jaw / neck side: painted over
    y=pos[...,1]/K; hs=cv2.cvtColor(img.clip(0,255).astype(np.uint8),cv2.COLOR_RGB2HSV)
    r,g,b=np.moveaxis(img,2,0); mx=img.max(2)
    bad=cov&(pid<=1)&(y>.45)&((g>r*.9)|(mx<85)&(y>.70)|(hs[...,1]<60)&(y>.52))                            # shirt / shadow colours on the arms
    bad|=cov&(pid==2)&(((r>g*1.02)&(mx>50)&(abs(nr[...,0])>.25))|(abs(nr[...,0])>.55)&(y<.80)&(b>g*.72)&(mx>60))   # arm / background on the shirt sides
    bad=nd.binary_dilation(bad,iterations=3)&cov&(pid<=2)
    tex=dilate(img,cov).clip(0,255).astype(np.uint8); tex=cv2.inpaint(tex,bad.astype(np.uint8)*255,5,cv2.INPAINT_TELEA)
    gr=np.median(tex[cov&(pid==2)&~bad&(abs(nr[...,0])>.6)],0); m2=cv2.GaussianBlur((bad&(pid==2)).astype(float),(0,0),1.5)[...,None]; tex=tex*(1-m2)+gr*m2; print('shirt side',gr)
    sk0=np.median(tex[cov&(pid<=1)&~bad&(y>.72)&(y<.79)],0); m3=cv2.GaussianBlur((cov&(pid<=1)&(y>.796)).astype(float),(0,0),3)[...,None]; tex=tex*(1-m3)+sk0*m3
    blk=cov&(pid==2)&(tex.max(2)<48)&(abs(pos[...,0])>12); inn=blk&(nd.distance_transform_edt(~(cov&(pid==2)&(tex[...,1]>98)&~bad))>9); m4=cv2.GaussianBlur(inn.astype(float),(0,0),1.2)[...,None]; tex=tex*(1-m4)+gr*m4
    # light sharpening (the picture is 720 px tall, upscaled by the unwrap)
    bl=cv2.GaussianBlur(tex.astype(float),(0,0),2.2); tex=np.clip(tex+.55*(tex-bl),0,255)
    # reflection strength in alpha, like the original players
    refl=np.array([32,32,54,40,40,24,24,30],float); al=dilate(np.where(cov,refl[pid],0)[...,None],cov)[...,0]
    lum=tex.max(2); al=np.where((dilate(pid[...,None],cov)[...,0]==7)&(lum<70),6,al); al=cv2.GaussianBlur(al,(0,0),2)
    A_=Image.fromarray(np.dstack([tex,al]).astype(np.uint8),'RGBA'); A_.save(OUTD+'/atlas.png')
    skin=np.median(tex[(pid==0)&(y>.60)&(y<.78)&cov&~bad],0); print('skin',skin)
    # ---- objects
    by=template(); tplt=by('M_MRF_JMB_D'); sign=cv.strip_sign(tplt); names=m['names']; h=crc(TAG+'/atlas'); allowed=cv.allowed_bones('game/Media/Wads/Players',fig)
    assert all(n in allowed for n in names if W[:,names.index(n)].any()),[n for n in names if n not in allowed]
    objs=[]; pn=['bras_D','bras_G','tshirt','jambe_D','jambe_G','chaussure_D','chaussure_G','tete']
    for p in range(8):
        ks=np.where(prt==p)[0]; ix={};vs=[];ts=[]
        for k in ks:
            t=[]
            for j in range(3):
                i=F[k,j]; uvc=tuple(np.round(UV[k,j]/N0,5)); key=(i,uvc)
                if key not in ix:
                    ix[key]=len(vs); o=[(names[b],float(W[i,b])) for b in np.argsort(-W[i])[:4] if W[i,b]>0]
                    vs.append((tuple(Bp[i]),tuple(Nb[i]),uvc,tuple(o)))
                t.append(ix[key])
            if len(set(t))==3: ts.append(tuple(t))
        objs.append(cv.build_object('%s_%s'%(TAG,pn[p]),tplt,h,vs,ts,sign)); print(pn[p],len(vs),len(ts),'bones',len(objs[-1]['7e']))
    # hands, racket from the originals
    tuk=read_ooo(open(S+'/x/TukurXX00/PlayerLod00.ooo','rb').read()); tt={e['hash']:e for e in read_texpak(open(S+'/x/TukurXX00/Tex.pak','rb').read())}
    st={e['hash']:e for e in read_texpak(open(S+'/x/Sampras00/Tex.pak','rb').read())}
    HS=0xc251af11; hh=crc(TAG+'/hand'); ents=[]; import copy
    he=st[HS]; hi=decode_level(he['data'],he['w'],he['h'],he['bpp']).astype(float); mask=np.zeros(hi.shape[:2],bool)
    extra={}
    for lod in('00','01'):
        src=read_ooo(open(S+'/x/Sampras00/PlayerLod%s.ooo'%lod,'rb').read()); L=[]
        for o in src['objs']:
            if b'MIN' in o['mesh']['name']:
                o=copy.deepcopy(o); _,_,u,_=decode(o); q=(u*[he['w'],he['h']]).astype(int); mask[np.clip(q[:,1],0,he['h']-1),np.clip(q[:,0],0,he['w']-1)]=True
                # stump of the hand narrowed inside the wristband
                vb=[]
                for fmt,cnt,data in o['vb']:
                    a=np.frombuffer(data,np.float32).reshape(cnt,-1).copy(); xx=abs(a[:,0]); ce=np.array([151.1,5.3]); q=.72+.28*sm((xx-70.5)/3.5)
                    a[:,1:3]=(a[:,1:3]-ce)*q[:,None]+ce; vb.append((fmt,cnt,a.tobytes()))
                o['vb']=vb
                o['mesh']['tex']=[(hh if a==HS else a,b) for a,b in o['mesh']['tex']]; L.append(o)
        rq=read_ooo(open(S+'/x/TukurXX00/PlayerLod%s.ooo'%lod,'rb').read()); R_=[copy.deepcopy(o) for o in rq['objs'] if o['mesh']['name'].startswith(b'_RAQ')]
        print('lod',lod,'hands',[(o['mesh']['name'],sum(c_ for _,c_,_ in o['vb'])) for o in L],'racket',[(o['mesh']['name'],[hex(a) for a,_ in o['mesh']['tex']]) for o in R_]); extra[lod]=L+R_
    msk=nd.binary_dilation(mask,iterations=6); cur=np.median(hi[msk][:,:3],0); gain=skin/cur; print('hand tone',cur,'gain',gain.round(2))
    hi[...,:3]=np.clip(hi[...,:3]*gain,0,255); H=Image.fromarray(hi.astype(np.uint8),'RGBA'); H.save(OUTD+'/hand.png')
    d,mi=encode(A_,8); ents.append(dict(type=0x10000001,hash=h,w=N0,h=N0,bpp=8,mips=mi,extra=[0,0],data=d))
    d,mi=encode(H,8); ents.append(dict(type=0x10000001,hash=hh,w=he['w'],h=he['h'],bpp=8,mips=mi,extra=[0,0],data=d))
    ents.append(st[cv.SPHERE]); have={h,hh,cv.SPHERE}
    for lod,L in extra.items():
        ob=[copy.deepcopy(o) for o in objs]+L
        for o in L:
            for a,_ in o['mesh']['tex']:
                if a not in have: ents.append((tt if a in tt else st)[a]); have.add(a)
        seen=set()
        for o in ob:
            if '7e' not in o: continue
            nw=[]
            for x_ in o['7e']: nw.append(x_[:16]+struct.pack('<I',int(x_[:4] in seen))); seen.add(x_[:4])
            o['7e']=nw
        d=write_ooo({'total':1,'objs':ob,'end':0}); open(OUTD+'/PlayerLod%s.ooo'%lod,'wb').write(d); read_ooo(d); print('PlayerLod'+lod,len(d))
    tp=write_texpak(ents); open(OUTD+'/Tex.pak','wb').write(tp); print('Tex.pak',len(tp),[(hex(e['hash']),e['w'],e['h']) for e in ents])
if __name__=='__main__': main()
