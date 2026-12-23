# Nadal v3: the game's own sleeveless body and jointed head (Blake: shoulders, arms, hands, eyelids, lips, eyes) reshaped and
# painted as Nadal; shorts, legs, shoes, hair and headband knot come from the user's 3D model (v2 output, out_v2).
import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from orig import *
import cv2, copy, scipy.ndimage as nd
import convert as cv, strip; cv.stripify=strip.stripify
from tex import write_texpak,encode
from ooo import write_ooo
OUTD=S+'/out3'; os.makedirs(OUTD,exist_ok=True); TAG='Nadal3'
BL=S+'/x/BlakeXX00'; L0,TB=objs(BL+'/PlayerLod00.ooo',BL+'/Tex.pak'); O={}
for o in L0: O.setdefault(o['name'],[]).append(o)
pick=lambda s:next(o for o in L0 if s in o['name'])
rgb=np.asarray(Image.open('Rafa/Rafa imagen.webp').convert('RGB')).astype(np.float32)
lum=lambda a:a@np.array([.3,.59,.11],np.float32)
bl=lambda a,s:cv2.GaussianBlur(a,(0,0),s)
def fillout(img,m):
    i=nd.distance_transform_edt(~m,return_distances=False,return_indices=True); return img[tuple(i)]
def raster(o,W_,H_,P=None):
    """bind position and normal of every texel"""
    P=o['P'] if P is None else P; pos=np.zeros((H_,W_,3),np.float32); nr=pos.copy(); cov=np.zeros((H_,W_),bool)
    for t in o['F']:
        q=o['U'][t]*[W_,H_]-.5; a=np.floor(q.min(0)-1).astype(int); b=np.ceil(q.max(0)+1).astype(int); a=np.maximum(a,0); b=np.minimum(b,[W_-1,H_-1])
        if (b<a).any(): continue
        X,Y=np.meshgrid(np.arange(a[0],b[0]+1),np.arange(a[1],b[1]+1)); d=(q[1,0]-q[0,0])*(q[2,1]-q[0,1])-(q[2,0]-q[0,0])*(q[1,1]-q[0,1])
        if abs(d)<1e-9: continue
        w1=((X-q[0,0])*(q[2,1]-q[0,1])-(q[2,0]-q[0,0])*(Y-q[0,1]))/d; w2=((q[1,0]-q[0,0])*(Y-q[0,1])-(X-q[0,0])*(q[1,1]-q[0,1]))/d; w0=1-w1-w2
        k=(w0>-.03)&(w1>-.03)&(w2>-.03); w=np.stack([w0,w1,w2],-1)[k]; pos[Y[k],X[k]]=w@P[t]; nr[Y[k],X[k]]=w@o['N'][t]; cov[Y[k],X[k]]=True
    return fillout(pos,cov),fillout(nr,cov),cov
def samp_(img,px,py): return cv2.remap(img.astype(np.float32),px.astype(np.float32),py.astype(np.float32),cv2.INTER_CUBIC,borderMode=cv2.BORDER_REPLICATE)
def tickmask():
    """the maker's tick already on his clothes, drawn sharp (512x512, unit square)"""
    from scipy.interpolate import splprep,splev
    def curve(a): tck,_=splprep(np.array(a).T,s=0,k=3); return np.stack(splev(np.linspace(0,1,60),tck),1)
    q=np.concatenate([curve([(.16,.34),(.03,.55),(.01,.70),(.10,.80),(.26,.76),(.60,.56),(1.,.32)]),curve([(1.,.32),(.55,.53),(.30,.605),(.17,.60),(.12,.50),(.16,.34)])]); m=np.zeros((512,512),np.uint8); cv2.fillPoly(m,[np.round(q*511).astype(np.int32)],255); return m.astype(np.float32)/255
TICK=tickmask()
def tick(img,U_,V_,col):
    """U_,V_: maps of unit coordinates (u right, v down)"""
    k=((U_>=0)&(U_<=1)&(V_>=0)&(V_<=1)); m=cv2.remap(bl(TICK,2.0),(U_*511).astype(np.float32),(V_*511).astype(np.float32),cv2.INTER_LINEAR)*k; img[:]=img*(1-m[...,None])+np.array(col,np.float32)*m[...,None]
# ------------------------------------------------ skin tone
arm=rgb[165:320]; m=(arm[...,0]>arm[...,1]*1.25)&(arm[...,0]>110); SK=np.array([180.,124.,92.]); print('picture skin',np.median(arm[m],0))
# ------------------------------------------------ geometry
def neckline(P):
    """V neck -> round neck; shirt and neck skin move together"""
    x,y,z=P.T; a=np.clip(abs(x),0,6.6); yV=150.3+ a*1.02-.03*(a>3)*(a-3); yC=157.3-6.6*np.sqrt(np.clip(1-(a/6.9)**2,0,1)); d=np.maximum(yV-yC,0)
    f=np.exp(-((y-yV)/3.2)**2)*sm((6.6-abs(x))/.8)*sm((4.6-z)/2.5)*(z<5); Q=P.copy(); Q[:,1]-=d*f; Q[:,2]-=.38*d*f; return Q
def armfat(P):
    s=np.sign(P[:,0]); t=abs(P[:,0]); u=np.clip((t-20.1)/28.6,0,1); cy=152.2-1.1*u; cz=6.1-.3*u; kb=np.where(s>0,.13,.07)
    g=1+kb*np.exp(-((t-34)/8.5)**2)+(kb*.75)*np.exp(-((t-53)/6.5)**2)+.0*sm((t-22)/3)*(1-sm((t-60)/4)); g=1+(g-1)*sm((t-21.3)/4)*(1-sm((t-62)/3.5)); Q=P.copy(); Q[:,1]=cy+(P[:,1]-cy)*g; Q[:,2]=cz+(P[:,2]-cz)*g; return Q
PX=4.115; LP=np.array([150.,71.6,20.]); LY=170.7-(LP-71.6)/PX     # bind height (after reshaping) <-> picture row
def face(P):
    x,y,z=P.T; Q=P.copy(); fr=sm((3.5-z)/4)*sm((y-156.5)/2.5)
    Q[:,1]-=.58*sm((170.0-y)/3.2)*fr                                                     # longer middle and lower face
    Q[:,0]*=1-(.045*sm((169.5-y)/5.5)*sm((abs(x)-1.6)/2.2)*sm((y-155)/3)*sm((8-z)/4))     # leaner cheeks and jaw
    nose=np.exp(-((y-168.2)/2.2)**2)*np.exp(-(x/1.5)**2)*sm((-7.2-z)/1.2); Q[:,2]-=.22*nose; Q[:,0]*=1-.07*np.exp(-((y-167.6)/1.5)**2)*sm((-6.8-z)/1.)*(abs(x)<2.6)
    lp=np.exp(-((y-164.5)/1.35)**4)*sm((-4.5-z)/1.5)*sm((3.9-abs(x))/1.); Q[:,1]=np.where(lp>0,Q[:,1]+(163.95-Q[:,1])*.20*lp,Q[:,1]); Q[:,0]*=1-.015*lp       # smaller mouth
    brow=np.exp(-((y-172.4)/.8)**2)*sm((4.8-abs(x))/1.5)*sm((-5.5-z)/1); Q[:,2]-=.16*brow; return Q
def eyeshift(P,k=.30):
    x,y,z=P.T; a=abs(x); w=sm((a-.6)/1.3)*sm((6.6-a)/2.0)*sm((y-167.6)/1.8)*sm((174.6-y)/2.0)*sm((-1.0-z)/2); Q=P.copy(); Q[:,0]+=np.sign(x)*k*w; return Q
VS=pick('VSG'); SH=pick('VET___000')
new={}
new[id(SH)]=neckline(SH['P']); new[id(VS)]=eyeshift(face(neckline(VS['P'])))
for o in L0:
    if 'CIL' in o['name'] or (o['kind']==0x79 and len(o['P'])==43): new[id(o)]=eyeshift(o['P'])
    if 'oeil' in o['name']: q=o['P'].copy(); q[:,0]+=np.sign(q[:,0])*.28; new[id(o)]=q
    if any(k in o['name'] for k in('EPL','BRS')): new[id(o)]=armfat(o['P'])
    if 'machoire' in o['name'] or (o['kind']==0x79 and len(o['P'])==356): q=o['P'].copy(); q[:,1]-=.55; q[:,2]+=.45; q[:,0]*=.86; new[id(o)]=q
# ------------------------------------------------ parts of the 3D model
OL,TO=objs(S+'/out_v2/PlayerLod00.ooo',S+'/out_v2/Tex.pak'); part=lambda s:next(o for o in OL if o['name']=='Nadal_'+s); atlas=np.asarray(Image.open(S+'/out_v2/atlas.png')).astype(np.float32); N0=atlas.shape[0]
def facecol(o): u=o['U'][o['F']].mean(1)*N0; return atlas[np.clip(u[:,1],0,N0-1).astype(int),np.clip(u[:,0],0,N0-1).astype(int),:3]
def radmap(P,F,c,ys,n=72,sub=6):
    """largest radius around a vertical axis, by height and angle (0 = front)"""
    w=np.array([(i,j,sub-i-j) for i in range(sub+1) for j in range(sub+1-i)])/sub; q=np.einsum('wk,tkd->twd',w,P[F]).reshape(-1,3); d=q[:,[0,2]]-np.array(c); r=np.hypot(*d.T); a=np.arctan2(d[:,0],-d[:,1]); 
    k=(np.round((a+np.pi)/(2*np.pi)*n).astype(int))%n; j=np.round((q[:,1]-ys[0])/(ys[1]-ys[0])).astype(int); ok=(j>=0)&(j<len(ys)); M=np.zeros((len(ys),n)); np.maximum.at(M,(j[ok],k[ok]),r[ok])
    e=M==0; M=np.where(e,fillout(np.tile(M,(1,3)),np.tile(~e,(1,3)))[:,n:2*n],M); return M
def rlook(M,ys,a,y):
    n=M.shape[1]; j=np.clip((y-ys[0])/(ys[1]-ys[0]),0,len(ys)-1); k=(a+np.pi)/(2*np.pi)*n; return nd.map_coordinates(np.c_[M,M[:,:1]],[j,k%n],order=1)
ts=part('tshirt'); col=facecol(ts); fy=ts['P'][ts['F']][:,:,1]; keep=(fy.max(1)<101)
Pt=ts['P'].copy(); q=sm((Pt[:,1]-93.5)/3)*.09; Pt[:,0]*=1-q; Pt[:,2]=4+(Pt[:,2]-4)*(1-q)
Ft=ts['F'][keep]; ct=col[keep]; white=(ct.max(1)-ct.min(1)<30)&(ct.min(1)>120); Ut=ts['U'].copy(); wu=ts['U'][Ft[white]].mean(1); wc=ts['P'][Ft[white]].mean(1)
from scipy.spatial import cKDTree
bad=~white&(ts['P'][Ft].mean(1)[:,1]>90); print('shorts',len(Ft),'recoloured',bad.sum())
# separate vertices for the recoloured faces
nn=cKDTree(wc).query(ts['P'][Ft[bad]].mean(1))[1]; Fb=Ft.copy(); base=len(Pt); vb=Ft[bad].ravel(); Pt=np.concatenate([Pt,Pt[vb]]); Nt=np.concatenate([ts['N'],ts['N'][vb]]); Ut=np.concatenate([Ut,np.repeat(wu[nn],3,0)]); It=ts['I']+[ts['I'][k] for k in vb]; Fb[bad]=np.arange(base,base+len(vb)).reshape(-1,3)
ysr=np.arange(90,112,1.); RS=radmap(Pt,Fb,(0,4),ysr); P=new[id(SH)]; d=P[:,[0,2]]-[0,4]; r=np.hypot(*d.T); a=np.arctan2(d[:,0],-d[:,1]); k=(P[:,1]<112); need=rlook(RS,ysr,a,np.minimum(P[:,1],100))+.9
g=np.where(k,np.maximum(r,r+(need-r)*(1-sm((P[:,1]-101)/9))),r)/r; print('hem push',(g[k].max()-1).round(3)); P[:,0]=d[:,0]*g; P[:,2]=4+d[:,1]*g
# ------------------------------------------------ head: skull map, headband, hair
C=(0.,2.2); ysh=np.arange(150,184,.5); Fh=VS['F']; 
_he=next(o for o in OL if o['name']=='Nadal_tete'); _c=facecol(_he); _m=_he['P'][_he['F']].mean(1); _k=((_c.max(1)>=60)|((abs(_m[:,0])<5.2)&(_m[:,2]<-3)))&~((_c.min(1)>118)&(_c.max(1)-_c.min(1)<34))&(_m[:,2]<4)&(_m[:,1]>152)
_P=_he['P'].copy(); _row=738-_P[:,1]*716/182.2; _P[:,1]=np.interp(-_row,-LP,LY); _P[:,0]*=.955; _z0=_P[:,2].copy()
_n=120; _ys=np.arange(155.5,176.5,.3); _a=(np.arange(_n)/_n*2-1)*np.pi; RV=radmap(new[id(VS)],VS['F'],(0.,2.2),_ys,n=_n,sub=12); _e=(abs(abs(_a)-.31)<.16)[None]&(abs(_ys-170.7)<.9)[:,None]; _dz=0.
for _ in range(4):
    Q_=_P.copy(); Q_[:,2]+=_dz; RT=radmap(Q_,_he['F'][_k],(0.,2.2),_ys,n=_n,sub=12); _dz+=np.median((RT-RV)[_e])
_f=abs(_a)<1.35; _d=RT-RV; print('depth shift',round(float(_dz),2),'shape difference cm',np.abs(_d[:,_f]).mean().round(2),np.percentile(_d[:,_f],[2,50,98]).round(2)); _d=nd.gaussian_filter(np.clip(_d,-1.6,1.6),(1.2,1.0),mode=('nearest','wrap'))
def halfway(P,k=1.):
    d=P[:,[0,2]]-np.array([0.,2.2]); r=np.hypot(*d.T); a=np.arctan2(d[:,0],-d[:,1]); x,y=abs(P[:,0]),P[:,1]; lim=1.42+.55*sm((166.3-y)/2.); w=k*sm((lim-abs(a))/.35)*sm((y-156.3)/1.8)*sm((176.2-y)/1.5)*(r>5)
    eye=sm(1.75-np.hypot((x-3.25)/1.75,(y-170.6)/1.05)); g=1+w*(1-eye)*rlook(_d,_ys,a,y)/np.maximum(r,1); Q=P.copy(); Q[:,0]*=g; Q[:,2]=2.2+d[:,1]*g; return Q
_o=new[id(VS)]; new[id(VS)]=halfway(new[id(VS)])
_p=new[id(VS)].copy(); _p[:,0]*=1+np.interp(_p[:,1],[157.4,159.6,160.8,162.6,165.4],[0,.12,.15,.095,0])*sm((4.5-_p[:,2])/4)*sm((abs(_p[:,0])-.8)/2.2); new[id(VS)]=_p          # square jaw of the model
for _y in(158.5,160,161.5,163,165,167):
    f_=lambda P,ex=True:np.percentile(abs(P[(abs(P[:,1]-_y)<.5)&(P[:,2]<3.)][:,0]),97).round(1)
    print('half width at',_y,'model',f_(Q_[np.unique(_he['F'][_k])]),'before',f_(_o),'now',f_(new[id(VS)])); newN={}
_i={}; _x=np.array([_i.setdefault(tuple(np.round(p_,2)),len(_i)) for p_ in new[id(VS)]]); _q=new[id(VS)][VS['F']]; _c3=np.cross(_q[:,1]-_q[:,0],_q[:,2]-_q[:,0]); _s=np.zeros((len(_i),3)); np.add.at(_s,_x[VS['F']].ravel(),np.repeat(_c3,3,0)); _s=_s[_x]; _s/=np.maximum(np.linalg.norm(_s,axis=1,keepdims=True),1e-9)
_g=(_s*VS['N']).sum(1); _s=np.where((_g>.2)[:,None],_s,VS['N']); print('normals kept from the original',(_g<=.2).sum(),'of',len(_g)); newN[id(VS)]=_s; Ph=new[id(VS)]; ear=(abs(Ph[:,0])>7.55)&(Ph[:,1]<173.6)&(Ph[:,1]>165); RH=radmap(Ph,Fh[~ear[Fh].any(1)],C,ysh); RH=nd.gaussian_filter(nd.maximum_filter(RH,(3,3),mode=('nearest','wrap')),(1,1.2),mode=('nearest','wrap'))
_an=np.abs(np.arange(72)/72*2-1)*180; _sd=(_an>45)&(_an<140); _j=int(np.argmin(abs(ysh-175.2))); RH[:_j,_sd]=np.minimum(RH[:_j,_sd],RH[_j][_sd]+.05)
def edge(a):
    q=abs(a)/np.pi; lo=np.interp(q,[0,.25,.5,.75,1],[175.1,174.5,172.9,171.3,170.6]); hi=np.interp(q,[0,.25,.5,.75,1],[180.0,179.5,177.8,175.8,174.6]); return lo,hi
def band():
    n=96; prof=[(-.02,-.25),(0,.26),(.10,.48),(.25,.58),(.4,.62),(.55,.62),(.7,.60),(.85,.54),(.95,.44),(1.,.28),(1.02,-.25)]; P=[];U=[];F=[]
    for k in range(n+1):
        a=-np.pi+2*np.pi*k/n; lo,hi=edge(a)
        for j,(t,h) in enumerate(prof):
            y=lo+(hi-lo)*t; w=.05*np.sin(9*a+j*1.1); r=max(rlook(RH,ysh,np.array([a]),np.array([y]))[0],0)+h+w*(0<j<10); P.append([C[0]+r*np.sin(a),y,C[1]-r*np.cos(a)]); U.append([k/n,.03+.94*(1-np.clip(t,0,1))])
    m=len(prof)
    for k in range(n):
        for j in range(m-1): A_,B_,C_,D_=k*m+j,k*m+j+1,(k+1)*m+j,(k+1)*m+j+1; F+=[[A_,B_,C_],[B_,D_,C_]]
    return np.array(P),np.array(U),np.array(F)
def normals(P,F):
    n=np.cross(P[F[:,1]]-P[F[:,0]],P[F[:,2]]-P[F[:,0]]); key={}; idx=np.array([key.setdefault(tuple(np.round(p,3)),len(key)) for p in P]); N=np.zeros((len(key),3)); np.add.at(N,idx[F].ravel(),np.repeat(n,3,0)); N/=np.maximum(np.linalg.norm(N,axis=1,keepdims=True),1e-9); return N[idx]
def orient(P,F,c):
    n=np.cross(P[F[:,1]]-P[F[:,0]],P[F[:,2]]-P[F[:,0]]); return F[:,::-1] if ((n*(P[F].mean(1)-c)).sum(1)>0).mean()<.5 else F
# winding used by the game: same sign as the originals
def wind(P,F,N): n=np.cross(P[F[:,1]]-P[F[:,0]],P[F[:,2]]-P[F[:,0]]); return np.sign((n*N[F].mean(1)).sum(1)).mean()
WS=wind(VS['P'],VS['F'],VS['N']); print('winding original',round(float(WS),2),'v2',round(float(wind(ts['P'],ts['F'],ts['N'])),2))
def outw(P,F,c):
    F=orient(P,F,c); N=normals(P,F); return (F if WS>0 else F[:,::-1]),N
Pb,Ub,Fb2=band(); Fb2,Nb_=outw(Pb,Fb2,np.array([0,174.5,2.2]))
he=part('tete'); hc=facecol(he); Hp=he['P'].copy(); Hp[:,1]+=1.2; m=Hp[he['F']].mean(1); dark=hc.max(1)<92; whit=(hc.min(1)>118)&(hc.max(1)-hc.min(1)<34)
aa=np.arctan2(m[:,0],-(m[:,2]-C[1])); lo,hi=edge(aa); knot=whit&(m[:,2]>9.5)&(abs(m[:,0])<5.5)&((m[:,1]<lo+.4)|(m[:,2]>rlook(RH,ysh,aa,m[:,1])+C[1]+.4))
crown=(m[:,1]>hi-.9); hair=(crown|(dark&(m[:,2]>3.6)&(m[:,1]<lo+1.5)&(m[:,1]>148)))&~knot
hu=he['U'].copy(); hF=he['F'].copy(); hP=Hp; hN=he['N']; hI=list(he['I'])
vc=atlas[np.clip(hu[:,1]*N0,0,N0-1).astype(int),np.clip(hu[:,0]*N0,0,N0-1).astype(int),:3].max(1); lightf=crown&((vc[hF]>80).any(1)|~dark); good=np.where(dark&(m[:,1]>174)&~(vc[hF]>70).any(1))[0]; nn_=cKDTree(m[good]).query(m[lightf])[1]; vb=hF[lightf].ravel(); b_=len(hu)
hu=np.concatenate([hu,he['U'][hF[good[nn_]]].reshape(-1,2)]); hP=np.concatenate([hP,hP[vb]]); hN=np.concatenate([hN,hN[vb]]); hI+= [he['I'][k] for k in vb]; hF[lightf]=np.arange(b_,b_+len(vb)).reshape(-1,3)
print('hair',hair.sum(),'knot',knot.sum(),'head faces',len(m))
def push(P,off):
    d=P[:,[0,2]]-np.array(C); r=np.hypot(*d.T); a=np.arctan2(d[:,0],-d[:,1]); Q=P.copy(); y=P[:,1]
    r2=np.where(y<181,np.maximum(r,rlook(RH,ysh,a,y)+off),r); lo,hi=edge(a); rv=rlook(RH,ysh,a,y); inb=(y>lo-.1)&(y<hi+.15)&((r<rv+3)|(abs(a)<2.3)); r2=np.where(inb,rv-.25,r2); nb=(y>=hi+.15)&(y<hi+2.); r2=np.where(nb,np.minimum(r2,rv+.35+.55*(y-hi)),r2)
    g=r2/np.maximum(r,.3); g=np.where(r<.5,1,g); Q[:,0]=C[0]+d[:,0]*g; Q[:,2]=C[1]+d[:,1]*g
    # crown: above the skull
    top=np.interp(np.hypot(Q[:,0],Q[:,2]-2.2),[0,2,4,6,7.5],[182.15,181.9,181.0,179.2,177.]); Q[:,1]=np.where((y>177.5),np.maximum(Q[:,1],top+.45),Q[:,1]); return Q
Hq=push(hP,.45); Hk=Hp.copy(); d=Hk[:,2]-(rlook(RH,ysh,np.arctan2(Hk[:,0],-(Hk[:,2]-C[1])),Hk[:,1])+C[1]); Hk[:,2]+=.9
# ------------------------------------------------ shirt texture
def shirt_tex():
    W_,H_=1024,512; pos,nr,cov=raster(SH,W_,H_,new[id(SH)]); x,y,z=np.moveaxis(pos,2,0)
    def plate(x0,x1):
        c=rgb[118:372,x0:x1].copy(); g=(c[...,1]>c[...,0]*1.04)&(c[...,1]>c[...,2]*1.25)&(c[...,1]>70); h,w=g.shape; g2=nd.binary_closing(np.pad(g,20),iterations=14)[20:-20,20:-20]; g2=nd.binary_fill_holes(g2); lb,n=nd.label(g2); g2=lb==1+np.argmax(nd.sum(g2,lb,range(1,n+1)))
        g2&=~nd.binary_dilation(c.max(2)<62,iterations=2); g2&=~((c[...,2]>c[...,0]*1.08)&(c[...,2]>c[...,1]*.80)); g2=nd.binary_erosion(g2,iterations=2); return fillout(c,g2),g2
    f,mf=plate(385,565); b,mb=plate(775,950)
    f[18:42,20:62]=cv2.inpaint(f.clip(0,255).astype(np.uint8),(cv2.rectangle(np.zeros(f.shape[:2],np.uint8),(22,20),(60,38),255,-1)),4,cv2.INPAINT_TELEA)[18:42,20:62]
    green=np.median(b[mb],0)
    for c,q in((f,mf),(b,mb)): e=nd.distance_transform_edt(nd.binary_fill_holes(q)); k=(sm((17-e)/9)*sm((1.0-lum(c)/lum(green))/.12)*(c[...,1]>c[...,0]*1.25))[...,None]; k=bl(k.astype(np.float32),1.2)[...,None]; c[:]=c*(1-k)+green*k
    py=353-(y-95.4)*3.38-118
    F_=samp_(cv2.resize(f,None,fx=4,fy=4,interpolation=cv2.INTER_LANCZOS4),(474.5-385+x*3.72)*4+1.5,py*4+1.5); B=samp_(cv2.resize(b,None,fx=4,fy=4,interpolation=cv2.INTER_LANCZOS4),(863-775-x*3.72)*4+1.5,py*4+1.5)
    F_=np.clip(F_+.8*(F_-bl(F_,2.5)),0,255); green=np.median(b[mb],0); print('green',green)
    mv=lambda q,cx_,sg:samp_(bl(nd.binary_fill_holes(q).astype(np.float32),1.5),cx_+sg*x*3.72,py); Mf=sm((mv(mf,474.5-385,1)-.55)/.4)[...,None]; Mb=sm((mv(mb,863-775,-1)-.55)/.4)[...,None]; F_=F_*Mf+green*.92*(1-Mf); B=B*Mb+green*.92*(1-Mb)
    w=sm(((6.2-z)+.0)/3.5*.5+.5+(-nr[...,2])*.35)[...,None]; side=(1-sm((np.abs(nr[...,2])-.10)/.35))[...,None]
    T=F_*w+B*(1-w); T=T*(1-side*.75)+green*side*.75
    cl=cv2.resize(dec(TB[SH['tex']])[...,:3].astype(np.float32),(W_,H_),interpolation=cv2.INTER_CUBIC); l=lum(cl); dt=l/bl(l,28); dt=np.where((l<95)|(bl((l<95).astype(np.float32),2)>.02),1,dt); T*=(1+.55*(np.clip(dt,.72,1.2)-1))[...,None]
    # black trims: neck, armholes; double stitch on the hem
    P=new[id(SH)]; key={}; idx=np.array([key.setdefault(tuple(np.round(p,2)),len(key)) for p in P]); from collections import Counter
    ct=Counter(tuple(sorted(e)) for t in idx[SH['F']] for e in((t[0],t[1]),(t[1],t[2]),(t[2],t[0]))); inv=np.array([p for p in key]); E=np.array([e for e,n in ct.items() if n==1]); q=np.concatenate([inv[E[:,0]]*(1-t)+inv[E[:,1]]*t for t in np.linspace(0,1,14)]); q1=q[q[:,1]>135]; q2=q[q[:,1]<112]
    d=cKDTree(q1).query(pos.reshape(-1,3))[0].reshape(H_,W_); k=(1-sm((d-1.0)/.22))[...,None]; T=T*(1-k)+np.array([22,23,26.])*(1+.5*sm(1-abs(d-.45)/.4))[...,None]*k; e=np.exp(-((d-1.35)/.16)**2)[...,None]; T*=1-.22*e
    d2=cKDTree(q2).query(pos.reshape(-1,3))[0].reshape(H_,W_); T*=(1-.25*np.exp(-((d2-1.6)/.14)**2))[...,None]
    # tick on his right chest
    ss=np.where((z<3)&(nr[...,2]<-.05)&(x<0),1,99); tick(T,(x+14.6)/6.2*ss+(ss>1)*5,(150.6-y)/6.2,(242,245,240))
    al=cv2.resize(dec(TB[SH['tex']])[...,3].astype(np.float32),(W_,H_)); al=np.minimum(al,70); return np.dstack([T,al]).clip(0,255).astype(np.uint8)
# ------------------------------------------------ face texture
def face_tex():
    W_,H_=1024,512; pos,nr,cov=raster(VS,W_,H_); x,y,z=np.moveaxis(pos,2,0); pos2,_,_=raster(VS,W_,H_,new[id(VS)]); src=dec(TB[VS['tex']]).astype(np.float32); T=cv2.resize(src[...,:3],(W_,H_),interpolation=cv2.INTER_CUBIC).clip(0,255); al=cv2.resize(src[...,3],(W_,H_))
    l=lum(T); u=np.arange(W_)[None]/W_; main=(np.broadcast_to(u,(H_,W_))>.12); hairm=bl(((T.max(2)<34)&main&((y>173)|(z>-2.5)|(abs(x)>5.5))).astype(np.float32),1.2)
    face_=main&(hairm<.4)
    # 1) his own sharp skin, brows removed, beard softened
    brow=main&(z<-3.5)&(y>171.55)&(y<174.6)&(abs(x)<6.4)&(l<bl(l,22)*.93); brow=nd.binary_dilation(brow,iterations=4)&(y>171.7); lid=main&(z<-3)&(abs(y-170.6)<1.15)&(abs(abs(x)-3.0)<2.3)
    B=cv2.inpaint(T.astype(np.uint8),brow.astype(np.uint8)*255,7,cv2.INPAINT_TELEA).astype(np.float32); lips=main&(z<-4)&(abs(y-164.55)<1.25)&(abs(x)<3.3); lp=bl(lips.astype(np.float32),3)
    beard=main&(y<168)&(y>152); w=bl(beard.astype(np.float32),10)*(1-lp); sm_=bl(B,2.2); B=B*(1-.85*w[...,None])+sm_*.85*w[...,None]
    ref_=np.median(B[face_&(y>165)&(y<170)&(abs(x)>3)&(z<0)],0); lowB=bl(np.where(face_[...,None],B,ref_),30); D=B/np.maximum(lowB,1); D=np.clip(D,.35,1.5)          # local detail with lips, nostrils, eyelids
    base=SK*np.array([1.0,.985,.97])
    # 2) light and features of the picture: landmarks brow, eye, nose, mouth, chin
    pyy=np.interp(pos2[...,1],LY,LP); xe=np.abs(x); pxx=471.9+pos2[...,0]*PX
    A_=rgb[10:150,420:530].copy(); sk_=(A_[...,0]>A_[...,2]*1.18)&(A_.max(2)>52); eye=np.zeros(sk_.shape,bool); 
    for ex in(458.4,485.2): eye|=(((np.arange(110)[None]+420-ex)/7.)**2+((np.arange(140)[:,None]+10-71.9)/3.1)**2)<1
    A_=cv2.inpaint(A_.clip(0,255).astype(np.uint8),(eye).astype(np.uint8)*255,5,cv2.INPAINT_TELEA).astype(np.float32)
    A4=cv2.resize(A_,None,fx=6,fy=6,interpolation=cv2.INTER_LANCZOS4); A4=np.clip(A4+1.1*(A4-bl(A4,7)),0,255); R=samp_(A4,(pxx-420)*6+2.5,(pyy-10)*6+2.5); fz=face_&(z<-1.5)&(nr[...,2]<-.30)&(y>157.5)&(y<175.5); din=nd.distance_transform_edt(nd.binary_fill_holes(nd.binary_opening((rgb[10:150,420:530,0]>rgb[10:150,420:530,2]*1.15)&(rgb[10:150,420:530].max(2)>60)))); wR=bl(fz.astype(np.float32),9)*bl(fz.astype(np.float32),2)*sm((samp_(din,pxx-420,pyy-10)-3.5)/6)*sm((6.4-abs(x))/2)*sm((y-158.5)/2.5)
    Rl=bl(R,34); ratio=np.clip(R/np.maximum(Rl,1),.36,1.28); ratio=.45*ratio+.55*(lum(ratio)[...,None])                                                # features only, without the side light of the picture
    X=base*D**.85*(1+(ratio**.80-1)*wR[...,None])
    # the picture itself on the whole front; past its outline the nearest skin goes on
    rows,cols=np.arange(140)[:,None]+10,np.arange(110)[None]+420; edge_=(din>7.5)|((din>3)&(rows>106)); hairy=(np.abs(cols-471.9)>21.5)&(rows<92)&(lum(A_)<92); browend=(np.abs(cols-471.9)>24.5)&(rows<78); inn=(edge_&~hairy&~browend).astype(np.float32)
    def spread(s): w_=bl(inn,s); return bl(A_*inn[...,None],s)/np.maximum(w_,1e-6)[...,None],w_
    Af=spread(40)[0]
    for s in(20,10,5,2.5): q_,w_=spread(s); k=np.clip((w_-.02)/.25,0,1)[...,None]; Af=Af*(1-k)+q_*k
    k=np.clip(bl(inn,1.0)*1.6-.6,0,1)[...,None]; Af=Af*(1-k)+A_*k; hi_=cv2.resize(Af.astype(np.float32),None,fx=6,fy=6,interpolation=cv2.INTER_CUBIC)
    hi_=np.clip(hi_+1.0*(hi_-bl(hi_,5)),0,255); Rf=samp_(hi_,(pxx-420)*6+2.5,(pyy-10)*6+2.5); a_=np.arctan2(abs(pos2[...,0]),2.2-pos2[...,2]); yy2=pos2[...,1]
    med=np.median(Rf[(wR>.8)],0); Rf=Rf*(SK*.98/med); q_=lum(Rf)[...,None]; Rf=Rf*(np.maximum(q_,8)/lum(SK))**-.11*np.where(q_>lum(SK),1,.985)
    wF=(face_&main).astype(np.float32); wF=bl(wF,4)*sm((1.30-a_)/.60)*sm((yy2-157.0)/2.2)*sm((177-yy2)/1.)*(z<3)
    fine=np.clip(l/np.maximum(bl(l,3.5),1),.80,1.2)*1.; lidw=bl(lid.astype(np.float32),2.5); por=1+(fine-1)*(.55*(1-lidw)*(1-.6*np.clip(w,0,1))+.9*lidw); por=np.where(l>25,por,1); crease=np.clip(lum(D),.6,1.)**.35*lp+(1-lp)
    cut=np.clip(lum(D),.55,1.05)**.55*lidw+(1-lidw); Rf=Rf*(por*crease*cut)[...,None]
    X=X*(1-wF[...,None])+Rf*wF[...,None]; ax_=abs(pos2[...,0]); hol=sm((ax_-3.0)/2.6)*sm((170.0-yy2)/4.5)*sm((yy2-155.5)/3)*sm((1.62-a_)/.45); X*=(1-.33*hol)[...,None]*np.array([1,.985,.97])**hol[...,None]
    X=X*(1+.10*lp)[...,None]
    # strands only where the picture has the brows
    rng=np.random.RandomState(3); bd=sm((.80-lum(samp_(np.clip(A4,0,255),(pxx-420)*6+2.5,(pyy-10)*6+2.5))/np.maximum(lum(Rl),1))/.22)*sm((yy2-171.0)/.5)*sm((174.2-yy2)/.6)*sm((5.7-abs(pos2[...,0]))/.7)*sm((abs(pos2[...,0])-.7)/.4)
    st=np.zeros((H_*2,W_*2),np.float32); fr=main&(z<-3)&(nr[...,2]<-.15); yy,xx=np.where(fr); tree=cKDTree(np.c_[pos2[fr][:,0],pos2[fr][:,1]])
    def tp(px_,py_): d,i=tree.query([px_,py_]); return np.array([xx[i],yy[i]],float)*2
    for s in(-1,1):
        for _ in range(700):
            bx=.9+rng.rand()*5.3; by=171.2+rng.rand()*2.4; an=np.radians(50*(1-(bx-.9)/5.3)**2+6+rng.randn()*9); ln=.35+.35*rng.rand(); p0=tp(s*bx,by); p1=tp(s*(bx+ln*np.cos(an)),by+ln*np.sin(an)*.8)
            if np.hypot(*(p0-p1))<60: cv2.line(st,tuple(np.round(p0*8).astype(int).tolist()),tuple(np.round(p1*8).astype(int).tolist()),float(.6+.4*rng.rand()),1,cv2.LINE_AA,3)
    st=cv2.resize(bl(st,.9),(W_,H_),interpolation=cv2.INTER_AREA); xb=abs(pos2[...,0]); tb_=np.clip((xb-1.15)/4.75,0,1); cb=172.15+.22*np.sin(np.pi*tb_**1.1)-.12*tb_**3; hb=.78*(1-.55*tb_**1.5)
    bz=sm((hb-abs(yy2-cb))/.38+.15)*sm((xb-1.0)/.5)*sm((6.1-xb)/.9)*(z<-1); k=np.clip(bz*(.62+.45*np.clip(st,0,1)),0,.92)[...,None]; X=X*(1-k)+np.array([40,23,17.])*k
    # 4) lips, eyelid line, light beard shadow
    X*=(1-.0*w*(1-lp)*sm((166-y)/3)*sm((abs(x)+1-(y-159)*.2)/2))[...,None]; X=X*(1-lp[...,None]*.30)+X*np.array([1.03,.93,.94])*lp[...,None]*.30
    # hair painted on the skull
    n=nd.gaussian_filter(rng.randn(H_,W_),(5,.8)); n/=n.std(); H=np.array([33,25,19.])*(1+.28*n)[...,None]; X=X*(1-hairm[...,None])+H*hairm[...,None]
    # ears, nostrils (left column): tone only
    side=~main; g=SK/np.median(T[40:140,10:80],0) if 0 else SK*.93/np.median(T[(~main)&(T.max(2)>70)&(np.arange(H_)[:,None]<150)],0); Xs=T*g; X=np.where(side[...,None],Xs,X)
    # skin under the jaw (own island, left bottom): tone of the neck instead of the grey beard
    r_,c_=np.mgrid[:H_,:W_]; isl=(r_>345)&(c_<146)&~((c_<50)&(r_<432)); nk=np.median(X[main&(y<157.5)&(hairm<.5)&(c_>=146)],0); d_=l/np.maximum(bl(l,12),1); X=np.where(isl[...,None],nk*.80*(1+.35*(np.clip(d_,.8,1.2)-1))[...,None],X)
    neck=main&(y<157.5)&(hairm<.5); print('neck tone',np.median(X[neck],0),'face',np.median(X[fz],0)); al=np.minimum(al,60)*(1-hairm)+10*hairm; return np.dstack([X,al]).clip(0,255).astype(np.uint8)
def skin_tex(h,ref_mask=None,k=1.,lo=40):
    t=dec(TB[h]).astype(np.float32); c=t[...,:3]; m=(c[...,0]>c[...,2]*1.2); med=np.median(c[m] if ref_mask is None else c[ref_mask],0); lw=bl(c,45); out=c/np.maximum(lw,1)*(lw**.55*med**.45); out=out*(SK*k/med); t[...,:3]=out; t[...,3]=np.minimum(t[...,3],90); print(hex(h),'median',med.round()); return t.clip(0,255).astype(np.uint8)
def cloth_tex():
    """headband (left 3/4) and wristband (rest): white terry"""
    rng=np.random.RandomState(1); H_,W_=256,1024; n=nd.gaussian_filter(rng.randn(H_,W_),(.8,.8)); n/=n.std(); w=nd.gaussian_filter(rng.randn(H_,W_),(7,60)); w/=w.std(); v=np.linspace(-1,1,H_)[:,None]; T=(222+3.0*n+6.5*w-20*abs(v)**5)[...,None]*np.array([1,1,1.005]); T=T.astype(np.float32)
    T[:,768:]=(224+3.4*n[:,768:]-14*abs(v)**6)[...,None]; X_,Y_=np.meshgrid(np.arange(W_),np.arange(H_)); tick(T,(X_-378)/58.+.5,(Y_-128)/215.+.52,(24,24,28)); tick(T,(X_-832)/58.+.5,(Y_-128)/145.+.55,(24,24,28)); tick(T,(X_-960)/58.+.5,(Y_-128)/145.+.55,(24,24,28)); return np.dstack([T,np.full((H_,W_),14.)]).clip(0,255).astype(np.uint8)
def wrist(s):
    """terry wristband around the end of the arm; weights of the nearest arm / hand vertices"""
    q='_G_' if s>0 else '_D_'; A_=[o for o in L0 if ('BRS' in o['name'] or 'MIN' in o['name']) and q in o['name']]; Pa=np.concatenate([new.get(id(o),o['P']) for o in A_]); Ia=sum([o['I'] for o in A_],[]); P=[];U=[];F=[];n=24; st=[(61.2,-.3),(61.3,.42),(62.2,.62),(65,.68),(68,.66),(69.4,.56),(70.0,.35),(70.1,-.3)]
    for i,(t,h) in enumerate(st):
        c=Pa[abs(abs(Pa[:,0])-np.clip(t,62,69.5))<1.6][:,1:]; mid=(c.min(0)+c.max(0))/2; ra=(c.max(0)-c.min(0))/2
        for k in range(n+1): a=2*np.pi*k/n; P.append([s*t,mid[0]+(ra[0]+h)*np.cos(a),mid[1]-(ra[1]+h)*np.sin(a)]); U.append([.75+.25*k/n,.04+.92*(t-61.2)/8.9])
    for i in range(len(st)-1):
        for k in range(n): a,b,c,d=i*(n+1)+k,i*(n+1)+k+1,(i+1)*(n+1)+k,(i+1)*(n+1)+k+1; F+=[[a,b,c],[b,d,c]]
    P,U,F=map(np.array,(P,U,F)); F,N=outw(P,F,np.array([s*65.6,151.,5.4])); tr=cKDTree(Pa); I=[]
    for p in P:
        d,i=tr.query(p,k=6); w={}
        for a,b in zip(1/(d+.2),i):
            for bn,x in Ia[b]: w[bn]=w.get(bn,0)+a*x
        o=sorted(w.items(),key=lambda x:-x[1])[:3]; t=sum(x for _,x in o); I.append([(b,x/t) for b,x in o])
    return P,N,U,F,I
def enc(t):
    """DXT5 with colour and alpha reduced apart (PIL's RGBA resize loses the colour where alpha is near 0)"""
    from tex import encode_dxt5
    h,w=t.shape[:2]; n=1; d=b''
    while (w>>n) or (h>>n): n+=1
    c,a=Image.fromarray(t[...,:3]),Image.fromarray(t[...,3])
    for k in range(n): z=(max(1,w>>k),max(1,h>>k)); d+=encode_dxt5(Image.fromarray(np.dstack([np.asarray(c.resize(z,Image.BOX)),np.asarray(a.resize(z,Image.BOX))])))
    return d,n
# ------------------------------------------------ write
def main():
    smpT=next(o for o in smp['objs'] if b'JMB_D' in o['mesh']['name']); sign=cv.strip_sign(smpT); HA,HF,HS_,HK,HC=[crc(TAG+q) for q in('/atlas','/face','/shirt','/skin','/cloth')]; HE,HP=crc(TAG+'/torso'),crc(TAG+'/pelo')
    def mk(name,P,N,U,F,I,h):
        F=np.asarray(F); us=np.unique(F); mp=np.full(len(P),-1); mp[us]=np.arange(len(us)); vs=[]
        for i in us:
            w=sorted(I[i],key=lambda q:-q[1])[:4]; s=sum(x for _,x in w); vs.append((tuple(P[i]),tuple(N[i]),tuple(U[i]),tuple((b,float(x/s)) for b,x in w)))
        ts_=[tuple(int(x) for x in t) for t in mp[F] if len(set(t))==3]; o=cv.build_object('%s_%s'%(TAG,name),smpT,h,vs,ts_,sign); print(name,len(vs),len(ts_)); return o
    hd=lambda n:[[('B_tête',1.)]]*n; mine=[mk('short',Pt,Nt,Ut,Fb,It,HA)]
    for q in('jambe_D','jambe_G','chaussure_D','chaussure_G'): o=part(q); mine.append(mk(q,o['P'],o['N'],o['U'],o['F'],o['I'],HA))
    mine.append(mk('pelo',Hq,hN,hu,hF[hair],hI,HP)); mine.append(mk('nudo',Hk,he['N'],np.stack([.06+.012*Hk[:,0]+.004*Hk[:,1]%.05,.5+.035*(Hk[:,1]-168)],1).clip(.01,.97)*[1,1],he['F'][knot],hd(len(Hk)),HC)); mine.append(mk('vincha',Pb,Nb_,Ub*[.75,1],Fb2,hd(len(Pb)),HC))
    for s,q in((-1,'D'),(1,'G')): mine.append(mk('muneq_'+q,*wrist(s),HC))
    rep={VS['tex']:HF,SH['tex']:HS_,pick('BRS_D')['tex']:HK,0x8069dfbd:HE}
    def orig_():
        res=[]
        for o in L0:
            n=o['name']
            if any(k in n for k in('VET___001','JMB','GNX','CSS','CHT','CHS','NED','_RAQ')) or (o['kind']==0x79 and len(o['P'])>1500): continue
            q=copy.deepcopy(o['o'])
            if id(o) in new:
                P=new[id(o)]; b0=0; vb=[]
                for f_,c,d in q['vb']: a=np.frombuffer(d,np.float32).reshape(c,-1).copy(); a[:,:3]=P[b0:b0+c]; a[:,3:6]=newN[id(o)][b0:b0+c] if id(o) in newN else a[:,3:6]; b0+=c; vb.append((f_,c,a.tobytes()))
                q['vb']=vb
            q['mesh']['tex']=[(rep.get(a,a),b) for a,b in q['mesh']['tex']]; res.append(q)
        return res
    ah=atlas.copy(); a_=ah[...,:3]; l_=lum(a_)[...,None]; k_=sm((a_.max(2)-58)/30)[...,None]; ah[...,:3]=a_*(1-k_)+np.array([40,30,23.])*(.75+.35*np.clip(l_/120,0,1))*k_; ah=np.clip(ah*[1.12,1.08,1.02,1],0,255)
    texs={HP:ah.astype(np.uint8),HA:atlas.astype(np.uint8),HF:face_tex(),HS_:shirt_tex(),HK:skin_tex(pick('BRS_D')['tex']),HC:cloth_tex(),HE:skin_tex(0x8069dfbd,k=.9)}
    for k,n in((HF,'face'),(HS_,'shirt'),(HK,'skin'),(HC,'cloth')): Image.fromarray(texs[k]).save(OUTD+'/%s.png'%n)
    ents=[]; 
    for k,t in texs.items(): d,mi=enc(t); ents.append(dict(type=0x10000001,hash=k,w=t.shape[1],h=t.shape[0],bpp=8,mips=mi,extra=[0,0],data=d))
    tt={e['hash']:e for e in read_texpak(open(S+'/x/TukurXX00/Tex.pak','rb').read())}; st={e['hash']:e for e in read_texpak(open(S+'/x/Sampras00/Tex.pak','rb').read())}; ents.append(st[cv.SPHERE]); have={e['hash'] for e in ents}
    for lod in('00','01'):
        rq=read_ooo(open(S+'/x/TukurXX00/PlayerLod%s.ooo'%lod,'rb').read()); R_=[copy.deepcopy(o) for o in rq['objs'] if o['mesh']['name'].startswith(b'_RAQ')]; a=orig_(); ob=a+copy.deepcopy(mine)+R_; seen=set()
        for o in ob:
            for h,_ in o['mesh']['tex']:
                if h not in have: ents.append(next(T_[h] for T_ in(TB,tt,st) if h in T_)); have.add(h)
            if '7e' in o:
                nw=[]
                for x_ in o['7e']: nw.append(x_[:16]+struct.pack('<I',int(x_[:4] in seen))); seen.add(x_[:4])
                o['7e']=nw
        d=write_ooo({'total':1,'objs':ob,'end':0}); open(OUTD+'/PlayerLod%s.ooo'%lod,'wb').write(d); read_ooo(d); print('lod',lod,len(d),len(ob),'objects')
    tp=write_texpak(ents); open(OUTD+'/Tex.pak','wb').write(tp); print('Tex.pak',len(tp))
if __name__=='__main__': main()
