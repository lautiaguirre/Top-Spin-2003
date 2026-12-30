# Juan Martin del Potro: the game's own polo-shirt body (Robredo: jointed head, collar, hands) fitted to the user's 3D model and painted
# from the user's picture (Delpo\); hair and headband knot are the model's own mesh, the headband is a ring over its skull.
#   python port\tools\delpotro\src\delpo.py <S>   -> S\out          (same method as djokovic\src\djoko.py)
# The picture is half the size of Djokovic's: it is read at twice its size, so every distance in pixels below is in that scale.
import os,sys; sys.path.insert(1,os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','..','djokovic','src'))
from base import *
import copy
from scipy.spatial import cKDTree
from collections import Counter
import convert as cv, strip; cv.stripify=strip.stripify
from tex import encode_dxt5
os.makedirs(OUT,exist_ok=True); TAG='Delpo'
BL=unpack('Robredo00'); L0,TB=objs(BL+'/PlayerLod00.ooo',BL+'/Tex.pak')
pick=lambda s,n=None:next(o for o in L0 if s in o['name'] and (n is None or len(o['P'])==n))
_p=np.asarray(Image.open('Delpo/Delpo 3D.webp').convert('RGBA')); _i=nd.distance_transform_edt(~nd.binary_erosion(nd.binary_opening(_p[...,3]>200,iterations=1)),return_distances=False,return_indices=True)
rgb=np.asarray(Image.fromarray(_p[...,:3][tuple(_i)]).resize((_p.shape[1]*2,_p.shape[0]*2),Image.LANCZOS)).astype(np.float32)      # colours go on past the outline
lum=lambda a:a[...,:3]@np.array([.3,.59,.11],np.float32); bl=lambda a,s:cv2.GaussianBlur(np.asarray(a,np.float32),(0,0),s)
SK=np.array([184.,125.,94.]); RED=np.array([37.,48.,80.]); HAIR=np.array([50.,36.,27.])                        # RED = colour of the shirt
# ---- picture <-> body (cm, front = -z, his right = -x): scale found by matching the outline of the model with the picture (97 %)
K=183.2; FR=(949.2,7.8048,1476.,7.8278); BK=(1721.5,7.8264,1481.9,7.868); EYE=170.75; HX=-.30; NOSE=.35                  # HX: the head is off centre in the picture
v,mf=model('Delpo/Delpo Modelo 3D.zip'); M=v*K*[1,1,-1]
# ------------------------------------------------ helpers
def fillout(img,m): i=nd.distance_transform_edt(~m,return_distances=False,return_indices=True); return img[tuple(i)]
def raster(o,W_,H_,P=None):
    P=o['P'] if P is None else P; pos=np.zeros((H_,W_,3),np.float32); nr=pos.copy(); cov=np.zeros((H_,W_),bool)
    for t in o['F']:
        q=(o['U'][t]-np.floor(o['U'][t].mean(0)))*[W_,H_]-.5; a=np.maximum(np.floor(q.min(0)-1).astype(int),0); b=np.minimum(np.ceil(q.max(0)+1).astype(int),[W_-1,H_-1])
        if (b<a).any(): continue
        X,Y=np.meshgrid(np.arange(a[0],b[0]+1),np.arange(a[1],b[1]+1)); d=(q[1,0]-q[0,0])*(q[2,1]-q[0,1])-(q[2,0]-q[0,0])*(q[1,1]-q[0,1])
        if abs(d)<1e-9: continue
        w1=((X-q[0,0])*(q[2,1]-q[0,1])-(q[2,0]-q[0,0])*(Y-q[0,1]))/d; w2=((q[1,0]-q[0,0])*(Y-q[0,1])-(X-q[0,0])*(q[1,1]-q[0,1]))/d; w0=1-w1-w2
        k=(w0>-.03)&(w1>-.03)&(w2>-.03); w=np.stack([w0,w1,w2],-1)[k]; pos[Y[k],X[k]]=w@P[t]; nr[Y[k],X[k]]=w@o['N'][t]; cov[Y[k],X[k]]=True
    return fillout(pos,cov),fillout(nr,cov),cov
def samp(img,px,py): return cv2.remap(np.asarray(img,np.float32),np.asarray(px,np.float32),np.asarray(py,np.float32),cv2.INTER_CUBIC,borderMode=cv2.BORDER_REPLICATE)
def radmap(P,F,c,ys,n=72,sub=6):
    """largest radius around a vertical axis, by height and angle (0 = front)"""
    w=np.array([(i,j,sub-i-j) for i in range(sub+1) for j in range(sub+1-i)])/sub; q=np.einsum('wk,tkd->twd',w,P[F]).reshape(-1,3); d=q[:,[0,2]]-np.array(c); r=np.hypot(*d.T); a=np.arctan2(d[:,0],-d[:,1])
    k=(np.round((a+np.pi)/(2*np.pi)*n).astype(int))%n; j=np.round((q[:,1]-ys[0])/(ys[1]-ys[0])).astype(int); ok=(j>=0)&(j<len(ys)); R=np.zeros((len(ys),n)); np.maximum.at(R,(j[ok],k[ok]),r[ok])
    e=R==0; return np.where(e,fillout(np.tile(R,(1,3)),np.tile(~e,(1,3)))[:,n:2*n],R)
def rlook(R,ys,a,y):
    n=R.shape[1]; j=np.clip((y-ys[0])/(ys[1]-ys[0]),0,len(ys)-1); k=(a+np.pi)/(2*np.pi)*n; return nd.map_coordinates(np.c_[R,R[:,:1]],[j,k%n],order=1)
def polar(P,c): d=P[:,[0,2]]-np.array(c); return np.hypot(*d.T),np.arctan2(d[:,0],-d[:,1])
def normals(P,F,near=3):
    n=np.cross(P[F[:,1]]-P[F[:,0]],P[F[:,2]]-P[F[:,0]]); key={}; idx=np.array([key.setdefault(tuple(np.round(p,near)),len(key)) for p in P]); N=np.zeros((len(key),3)); np.add.at(N,idx[F].ravel(),np.repeat(n,3,0)); N/=np.maximum(np.linalg.norm(N,axis=1,keepdims=True),1e-9); return N[idx]
new={}; newN={}; wrapg=lambda a,s:nd.gaussian_filter(a,s,mode=('nearest','wrap'))
# ------------------------------------------------ head
VS=pick('VSG'); C=(0.,2.2); Mh=M.copy(); Mh[:,0]-=HX*sm((M[:,1]-138)/14); Mh[:,1]+=.55*sm((M[:,1]-150)/8); cen=Mh[mf].mean(1)
knot=(cen[:,1]<174.2)&(cen[:,1]>160.9)&(M[mf].mean(1)[:,1]>160.6)&(abs(cen[:,0])<7)&(cen[:,2]>np.interp(cen[:,1],[158,161.5,165,168,170.5,173,174.2],[8.6,8.6,8.9,9.6,11.2,11.9,12.3])); headf=(cen[:,1]>156)&~knot; print('knot faces',knot.sum())
def lift(P):
    """features to the heights of the picture (chin lower, brows a little lower)"""
    Q=P.copy(); w=sm((3.5-P[:,2])/4)*sm((P[:,1]-154)/3); Q[:,1]+=w*(np.interp(P[:,1],[156,160.2,163.3,164.45,166.7,170.75,172.4,178],[-1.2,-1.65,-.6,-.52,-.12,0,-.30,0])); return Q
Ph=lift(VS['P']); ys=np.arange(156,184,.3); n_=120; ear=lambda P:(abs(P[:,0])>7.25)&(P[:,1]>164.5)&(P[:,1]<172.8)&(P[:,2]>-1.5)&(P[:,2]<8)
earV=ear(Ph); RV=radmap(Ph,VS['F'][~earV[VS['F']].any(1)],C,ys,n_,12); fh=mf[headf]; fh=fh[~ear(Mh)[fh].any(1)]
an=(np.arange(n_)/n_*2-1)*np.pi; ref=(abs(abs(an)-.33)<.16)[None]&(abs(ys-EYE)<.9)[:,None]; dz=0.
for _ in range(5):
    Q=Mh.copy(); Q[:,2]+=dz; RT=radmap(Q,fh,C,ys,n_,12); dz+=float(np.median((RT-RV)[ref]))
Mh[:,2]+=dz; RT=radmap(Mh,fh,C,ys,n_,12); D=RT-RV; print('head depth shift',round(dz,2),'difference cm',np.percentile(D[abs(ys-168)<9],[2,25,50,75,98]).round(2)); D=np.maximum(D,-2.2+1.5*(sm((np.degrees(abs(an))-95)/25)[None]*sm((171.5-ys)/6)[:,None])); D=(D+np.roll(D[:,::-1],1,1))/2; D=wrapg(np.clip(D,-2.2,2.2),(2.0,1.1)); _n=np.exp(-(an/.30)**4)[None]*sm((ys-165.2)/.8)[:,None]*sm((171.5-ys)/1.5)[:,None]; print('nose',D[:,n_//2][[int((q-156)/.3) for q in(166,167,168,169,170)]].round(2)); D=D*(1-_n)+np.clip(D,-.3,NOSE)*_n
r,a=polar(Ph,C); y=Ph[:,1]; w=sm((y-157.2)/2.2)*(r>4.6); eye=sm(1.75-np.hypot((abs(Ph[:,0])-3.0)/1.75,(y-EYE)/1.0)); mouth=.55*sm(1.6-np.hypot(Ph[:,0]/2.9,(y-164.4)/1.0)); g=1+w*(1-eye)*(1-mouth)*rlook(D,ys,a,y)/np.maximum(r,1)
Pv=Ph.copy(); Pv[:,0]*=g; Pv[:,2]=C[1]+(Ph[:,2]-C[1])*g
BACK=[8.6,8.9,9.8,10.9,11.6,11.9]
# nose: the model's profile (tip and bridge) is already in D; nothing inside the skull may cross the hair
def hairline(a): return np.interp(np.degrees(abs(a)),[0,40,56,64,70,75,80,87,90,94,100,112,121,130,142,155,180],[178,177.5,175.5,172.8,169.6,167.6,167.4,168.2,169.5,171.2,171.0,168.6,166.0,164.2,163.0,162.2,161.8])
def edge(a): q=abs(a)/np.pi; return np.interp(q,[0,.25,.5,.75,1],[175.2,174.5,172.5,171.1,170.7]),np.interp(q,[0,.25,.5,.75,1],[180.4,179.7,177.7,175.7,174.0])     # headband
def capline(a): return edge(a)[1]-.75
q=(abs(cm0:=np.degrees(an))>168); print('back radius: model',[(round(float(ys[k]),1),round(float(RT[k][q].mean()),1)) for k in range(8,58,7)],'game',[round(float(RV[k][q].mean()),1) for k in range(8,58,7)])
RS=np.array(RT); r,a=polar(Pv,C); under=(Pv[:,1]>edge(a)[0]+.8); tgt=rlook(wrapg(RS,(1,1)),ys,a,np.minimum(Pv[:,1],181))-.45; g=np.where(under&(r>1),np.minimum(1,tgt/np.maximum(r,.3)),1); Pv[:,0]*=g; Pv[:,2]=C[1]+(Pv[:,2]-C[1])*g; Pv[:,1]=np.where(under,np.minimum(Pv[:,1],181.6),Pv[:,1]); new[id(VS)]=Pv
r,a=polar(Pv,C); back=sm((abs(a)-1.9)/.5)*sm((Pv[:,1]-160.5)/2)*(1-under)*(abs(Pv[:,0])<7.5); lim=np.interp(Pv[:,1],[158,163,166,169,172,174],BACK); g=np.where(r>lim,1+(lim/np.maximum(r,1)-1)*back,1); Pv[:,0]*=g; Pv[:,2]=C[1]+(Pv[:,2]-C[1])*g
r,a=polar(Pv,C); g=1-.075*sm((abs(a)-1.3)/.5)*sm((Pv[:,1]-151)/2)*(1-sm((Pv[:,1]-160.4)/1.6)); Pv[:,0]*=g; Pv[:,2]=C[1]+(Pv[:,2]-C[1])*g      # the nape stays inside the collar
Nv=normals(Pv,VS['F'],2); s=np.sign((Nv*VS['N']).sum()); Nv*=s; k=(Nv*VS['N']).sum(1)<.2; Nv[k]=VS['N'][k]; newN[id(VS)]=Nv; print('normals kept',k.sum(),'of',len(k),'sign',s); WS=s
# hair: the crown of the model itself, weightless on the head bone
cm=Mh[mf].mean(1); rc,ac=polar(cm,C); hairF=mf[(cm[:,1]>capline(ac)-.9)&(cm[:,1]>170)&~knot]; Hp=Mh.copy(); r,a=polar(Hp,C); e=sm((Hp[:,1]-capline(a)-.1)/.7); rs=rlook(wrapg(RS,(1,1)),ys,a,Hp[:,1]); low=(Hp[:,1]<179); g=np.where(low,(r*e+np.minimum(r,rs-.55)*(1-e)+.10*e)/np.maximum(r,.3),1); Hp[:,0]*=g; Hp[:,2]=C[1]+(Hp[:,2]-C[1])*g
hn=normals(Hp,hairF); ctr=np.array([0,174,2.2]); out=((hn*(Hp-ctr)).sum(1)[np.unique(hairF)]>0).mean(); 
if (out>.5)!=(WS>0): hairF=hairF[:,::-1]; hn=-hn
hn=hn if ((hn*(Hp-ctr)).sum(1)[np.unique(hairF)]>0).mean()>.5 else -hn; print('hair faces',len(hairF),'top',Hp[np.unique(hairF)][:,1].max().round(1),'skull top',Pv[:,1].max().round(1))
# ------------------------------------------------ shirt, shorts, legs: cross-sections of the model
SH=pick('VET___002'); SO=pick('VET___003'); fc=M[mf].mean(1)
def widths(P,F,ys,sel=None,sub=16):
    """centre and half width (x, z) of the cross-sections"""
    w=np.array([(i,j,sub-i-j) for i in range(sub+1) for j in range(sub+1-i)])/sub; q=np.einsum('wk,tkd->twd',w,P[F]).reshape(-1,3); o=[]
    for y0 in ys: p=q[abs(q[:,1]-y0)<.6]; lo,hi=np.percentile(p,[.5,99.5],axis=0) if len(p) else (np.zeros(3),np.zeros(3)); o.append([(lo[0]+hi[0])/2,(lo[2]+hi[2])/2,(hi[0]-lo[0])/2,(hi[2]-lo[2])/2])
    return np.array(o)
armM=(abs(M[:,0])>17.2+np.clip((M[:,1]-100)*.10,0,3.2))&(M[:,1]>75)&(M[:,1]<152); trunk=mf[~armM[mf].any(1)]
yt=np.arange(100,127,2.); A_=widths(M,trunk[(fc[~armM[mf].any(1)][:,1]>93)],yt); sf=SH['F'][(abs(SH['P'][SH['F']][:,:,0])<26).all(1)]; B_=widths(SH['P'],sf,yt); A_[:,2]=np.interp(yt,[97,104,112,120,126],[19.2,18.9,18.5,18.1,17.8]); rx=nd.gaussian_filter1d(A_[:,2]/B_[:,2],1.5,mode='nearest'); rz=nd.gaussian_filter1d(A_[:,3]/B_[:,3],1.2,mode='nearest'); print('shirt width ratio',rx.round(2)[::3],'depth',rz.round(2)[::3])
rx,rz=np.clip(rx,.88,1.08),np.clip(rz,.86,1.08); P=SH['P'].copy(); f=1-sm((P[:,1]-112)/15); gx=1+(np.interp(P[:,1],yt,rx)-1)*f; gz=1+(np.interp(P[:,1],yt,rz)-1)*f; zc=np.interp(P[:,1],yt,B_[:,1]); P[:,0]*=gx; P[:,2]=zc+(P[:,2]-zc)*gz; new[id(SH)]=P
shz=lambda y:np.interp(y,yt,B_[:,1]); topx=float(np.interp(100,yt,rx)); topz=float(np.interp(100,yt,rz))
def limb(names,ysl,mlo,mhi,lim):
    """both legs: half widths of the model / of the game body, by height"""
    res=[]
    for s_,q in((-1,'D'),(1,'G')):
        fm=mf[(np.sign(fc[:,0])==s_)&(fc[:,1]>mlo)&(fc[:,1]<mhi)&(abs(fc[:,0])<24)]; P=[];F=[];o=0
        for nm in names: ob=pick('%s_%s'%(nm,q)); P.append(ob['P']);F.append(ob['F']+o);o+=len(ob['P'])
        a_,b_=widths(M,fm,ysl),widths(np.concatenate(P),np.concatenate(F),ysl); res.append(np.stack([a_[:,2]/b_[:,2],a_[:,3]/b_[:,3]],1))
    g=np.clip(nd.gaussian_filter1d((res[0]+res[1])/2,1.2,axis=0,mode='nearest'),*lim); return g
yl=np.arange(26,56,2.); GL=limb(('GNX','JMB'),yl,20,60,(.88,1.14)); print('leg ratio x',GL[:,0].round(2)[::3],'z',GL[:,1].round(2)[::3])
def legfit(P,inner=True):
    """scale of the section around the axis of the leg"""
    cx,cz=axis(P); q=np.stack([np.interp(P[:,1],yl,GL[:,k]) for k in(0,1)],1); q=1+(q-1)*(sm((P[:,1]-19)/6)*(1-sm((P[:,1]-56)/5)))[:,None]; q=q*(1-.16*inner*(1-sm((P[:,1]-25.)/1.8)))[:,None]; Q=P.copy(); Q[:,0]=cx+(P[:,0]-cx)*q[:,0]; Q[:,2]=cz+(P[:,2]-cz)*q[:,1]; return Q
_ax={}
for s_,q in((-1,'D'),(1,'G')):
    P=np.concatenate([pick('%s_%s'%(n,q))['P'] for n in('GNX','JMB','CHT')]); yy=np.arange(6,62,3.); _ax[s_]=(yy,np.array([[(p[:,0].min()+p[:,0].max())/2,(p[:,2].min()+p[:,2].max())/2] for p in(P[abs(P[:,1]-y0)<3.2] for y0 in yy)]))
def axis(P): s_=-1 if P[:,0].mean()<0 else 1; yy,c=_ax[s_]; return np.interp(P[:,1],yy,c[:,0]),np.interp(P[:,1],yy,c[:,1])
for o in L0:
    if any(k in o['name'] for k in('GNX','JMB')): new[id(o)]=legfit(o['P'])
    if 'CHT' in o['name']:                       # socks: as high as in the picture, over the calf
        P=o['P'].copy(); t=np.clip((P[:,1]-10)/9.4,0,1); P[:,1]+=3.6*t; cx,cz=axis(P); q=[p for p in L0 if 'JMB' in p['name'] and p['name'][10]==o['name'][10]][0]; lg=legfit(q['P'],False); k=P[:,1]>17.5
        ax_=np.stack(axis(lg),1); L_=lg.copy(); L_[:,[0,2]]-=ax_; Rl=radmap(L_,q['F'],(0,0),np.arange(18,30.),24,8); r=np.hypot(P[:,0]-cx,P[:,2]-cz); rl=rlook(Rl,np.arange(18,30.),np.arctan2(P[:,0]-cx,-(P[:,2]-cz)),np.maximum(P[:,1],18.)); g=np.where(k,np.maximum(r,rl+.55)/r,1); g=1+(g-1)*sm((P[:,1]-16.5)/2.5); P[:,0]=cx+(P[:,0]-cx)*g; P[:,2]=cz+(P[:,2]-cz)*g; new[id(o)]=P
ys2=np.arange(60,96,2.); s2=[]
P=SO['P'].copy(); R1=widths(M,mf[(fc[:,1]>56)&(fc[:,1]<98)&(abs(fc[:,0])<20.6)&~(armM[mf].any(1)&(abs(fc[:,0])>19.5))],ys2); R2=widths(SO['P'],SO['F'],ys2); R1[:,2]=np.interp(ys2,[62.3,68.3,81.7,95.2],[23.1,22.6,20.9,19.1]); R1[:,3]=np.where(ys2<66,R1[ys2>=66][0,3]/R2[ys2>=66][0,3]*R2[:,3],R1[:,3]); r2=np.clip(nd.gaussian_filter1d(R1[:,2:]/np.maximum(R2[:,2:],1),1.5,axis=0,mode='nearest'),.88,1.08); print('shorts ratio x',r2[::4,0].round(2),'z',r2[::4,1].round(2))
f=sm((96-P[:,1])/8)[:,None]; g=1+(np.stack([np.interp(P[:,1],ys2,r2[:,k]) for k in(0,1)],1)-1)*f; up=sm((P[:,1]-90)/8); zc=np.interp(P[:,1],ys2,R2[:,1]); P[:,0]*=g[:,0]*(1-up*(1-min(topx,1.))); P[:,2]=zc+(P[:,2]-zc)*g[:,1]*(1-up*(1-min(topz,1.))); new[id(SO)]=P
# ------------------------------------------------ textures
def native(o,k=2): e=TB[o['tex']]; return cv2.resize(dec(e).astype(np.float32),(e['w']*k,e['h']*k),interpolation=cv2.INTER_CUBIC).clip(0,255)
def plate(cf,mask_col):
    """front / back picture spread beyond the outline of the garment"""
    m=nd.binary_erosion(nd.binary_opening(mask_col,iterations=1),iterations=3); l,n=nd.label(m); m=l==1+np.argmax(nd.sum(m,l,range(1,n+1))); return fillout(cf,m),m
def tickmask():
    """the mark on his clothes, drawn sharp (512x512, unit square)"""
    from scipy.interpolate import splprep,splev
    def curve(a): tck,_=splprep(np.array(a).T,s=0,k=3); return np.stack(splev(np.linspace(0,1,60),tck),1)
    q=np.concatenate([curve([(.16,.34),(.03,.55),(.01,.70),(.10,.80),(.26,.76),(.60,.56),(1.,.32)]),curve([(1.,.32),(.55,.53),(.30,.605),(.17,.60),(.12,.50),(.16,.34)])]); m=np.zeros((512,512),np.uint8); cv2.fillPoly(m,[np.round(q*511).astype(np.int32)],255); return bl(m.astype(np.float32)/255,2.)
TICK=tickmask()
def tick(T,U_,V_,col,keep=True):
    k=(U_>=0)&(U_<=1)&(V_>=0)&(V_<=1)&keep; m=(cv2.remap(TICK,(U_*511).astype(np.float32),(V_*511).astype(np.float32),cv2.INTER_LINEAR)*k)[...,None]; T[:]=T*(1-m)+np.array(col,np.float32)*m
def shirt_tex():
    T=native(SH); H_,W_=T.shape[:2]; pos,nr,cov=raster(SH,W_,H_,new[id(SH)]); p0,_,_=raster(SH,W_,H_); x,y,z=np.moveaxis(pos,2,0); l=lum(T); al=T[...,3]
    # black bars, badge and zip of the original out
    lc=cv2.morphologyEx(l,cv2.MORPH_CLOSE,cv2.getStructuringElement(cv2.MORPH_ELLIPSE,(17,17))); q=bl(((abs(x)>17)&(y>146)).astype(np.float32),3); l=l*(1-q)+bl(lc,7)*q
    m=cov&((l<bl(np.where(l>110,l,200),14)*.80)&(l<150)|(l<115)); m=nd.binary_dilation(nd.binary_opening(m,iterations=1),iterations=6); l=fillout(l,cov&~m); w_=bl(m.astype(np.float32),2); l=l*(1-w_)+bl(l,9)*w_
    d=np.clip(l/np.maximum(bl(l,40),1),.6,1.35)**1.5; N_=RED*np.clip(d,.45,1.3)[...,None]
    isred=(rgb[...,2]>rgb[...,0]*1.35)&(rgb[...,2]>38)
    def pl(cx,x0,x1,y0,y1):
        c=rgb[y0:y1,x0:x1]; k=isred[y0:y1,x0:x1]; k=nd.binary_fill_holes(nd.binary_closing(k,iterations=2)); f,q=plate(c,k); return f,q
    c=rgb[336:366,988:1050]; save=c.copy(); c[:]=cv2.inpaint(c.astype(np.uint8),cv2.rectangle(np.zeros(c.shape[:2],np.uint8),(3,3),(c.shape[1]-4,c.shape[0]-4),255,-1),4,cv2.INPAINT_TELEA)
    F_,mF=pl(949,780,1115,225,735); B_,mB=pl(1721,1555,1885,215,735)
    pf=(FR[0]+FR[1]*(x+HX*sm((y-138)/14))-780,FR[2]-FR[3]*y-225); pb=(BK[0]-BK[1]*x-1555,BK[2]-BK[3]*y-215)
    def flat(c,q,k=.62):
        """the picture's own light softened: folds and seams stay"""
        med=np.median(c[q],0); w=bl(q.astype(np.float32),26); lo=bl(c*q[...,None],26)/np.maximum(w,1e-3)[...,None]; o=c*(np.median(lum(c)[q])/np.maximum(lum(lo),1))[...,None]**k; return o*(RED/np.median(o[q],0))
    f_,b_=samp(flat(F_,mF),*pf),samp(flat(B_,mB),*pb); f_=np.clip(f_+.6*(f_-bl(f_,3)),0,255)
    inF=sm((samp(nd.distance_transform_edt(mF).astype(np.float32),*pf)-3)/9); inB=sm((samp(nd.distance_transform_edt(mB).astype(np.float32),*pb)-3)/9)
    seam=16.5-6.5*sm((y-128)/20)                                     # the raglan seams, sleeves and collar stay the game's
    body=sm((seam-abs(x))/3.)*(1-sm((y-149.5)/2.)); wf=body*inF*sm((-nr[...,2]-.15)/.4)*(z<7); wb=body*inB*sm((nr[...,2]-.15)/.4)*(z>4); rest=.45+.55*np.clip(d,.5,1.2)
    T3=N_*(1-(wf+wb)[...,None])+(f_*wf[...,None]+b_*wb[...,None])*rest[...,None]**.5; isl=(p0[...,1]>150.5)&(abs(x)<13)                       # collar
    rgb[336:366,988:1050]=save; T3=fillout(T3,cov); keep=(nr[...,2]<-.1)&(z<6)
    # badge drawn from the picture at full sharpness
    tick(T3,(x-6.0)/6.4,(143.7-y)/6.4+.56,(238,240,244),keep&(x>0))
    alp=np.clip(np.where(m,np.median(al[cov]),al),0,54); print('shirt',np.median(T3[cov],0).round()); return np.dstack([T3,np.where(cov,alp,30)]).clip(0,255).astype(np.uint8)
def shorts_tex():
    T=native(SO); H_,W_=T.shape[:2]; pos,nr,cov=raster(SO,W_,H_,new[id(SO)]); x,y,z=np.moveaxis(pos,2,0); l=lum(T); al=T[...,3]
    m=(l<bl(l,30)*.62)|(l<95); m=nd.binary_dilation(m,iterations=5); l=cv2.inpaint(l.clip(0,255).astype(np.uint8),m.astype(np.uint8)*255,11,cv2.INPAINT_TELEA).astype(np.float32); med=np.median(l[cov]); l=l*(214/med)**1.0
    a=np.clip(l,60,244); T3=a[...,None]*np.array([1.0,.995,1.0]); 
    k=(z<2)&(x>0)&(nr[...,2]<0); tick(T3,(x-14.6)/4.6,(64.6-y)/4.6+.56,(28,30,38),k); return np.dstack([T3,np.minimum(al,45)]).clip(0,255).astype(np.uint8)
def shoe_tex():
    T=native(pick('CHS')); c=T[...,:3]; l=lum(c); h=cv2.cvtColor(c.astype(np.uint8),cv2.COLOR_RGB2HSV).astype(np.float32); H_,W_=l.shape; yy,xx=np.mgrid[:H_,:W_]; yy=yy/H_;xx=xx/W_
    hb=(xx>.80)&(xx<.93)&(yy>.05)&(yy<.27); l=np.where(bl(hb.astype(np.float32),2)>.5,bl(l,9),l); l0=l; l=np.where((yy<.60)|(xx>=.76),np.maximum(l,95+.55*l),l)
    blue=sm((c[...,2]-c[...,0]-13)/14); blue=np.maximum(blue,sm(bl(hb.astype(np.float32),3)*2-.5)*bl(blue,9)*1.3).clip(0,1); blue=bl(blue,1.0); sole=(yy>.60)&(xx<.76); k=l/np.maximum(np.median(l[(blue>.6)]),1)
    white=np.clip(l*1.10+12,0,246)[...,None]*np.array([1.,.995,.99]); red=np.array([30,58,92.])*np.clip(.55+.5*k,.5,1.35)[...,None]; o=white*(1-blue[...,None])+red*blue[...,None]
    t=np.clip(l/110,.25,1.5)[...,None]; o=np.where(sole[...,None]&(l<205)[...,None],np.array([32,56,86.])*(.45+.55*t),o)
    pos,_,cov=raster(pick('CHS'),W_,H_); toe=sm((-pos[...,2]-9)/5); s_=sm((1.0+.9*toe-pos[...,1])/.35)*cov*(yy<.6); s_=bl(s_,.8)[...,None]; o=o*(1-s_)+np.array([34,58,88.])*np.clip(.6+.4*l/np.median(l),.6,1.15)[...,None]*s_
    return np.dstack([o,T[...,3]]).clip(0,255).astype(np.uint8)
def lace_tex():
    t=dec(TB[pick('NED')['tex']]).astype(np.float32); l=lum(t); t[...,:3]=np.clip(150+.75*l+.35*(l-bl(l,3)),0,240)[...,None]*np.array([.97,.985,1.]); return t.clip(0,255).astype(np.uint8)
def sock_tex():
    o_=next(o for o in L0 if 'CHT_G' in o['name']); T=native(o_,4); H_,W_=T.shape[:2]; pos,_,cov=raster(o_,W_,H_,new[id(o_)]); y=pos[...,1]; X=np.arange(W_)[None]; n=strands(H_,W_,4,(1.2,.7)); l=226*(1+.030*np.sin(X/W_*2*np.pi*58)+.016*n)*(1-.07*np.exp(-((y-22.3)/.16)**2)-.05*np.exp(-((y-21.7)/.12)**2)); o=l[...,None]*np.ones(3)
    k=cov&(pos[...,0]>axis(new[id(o_)])[0].mean()); u=(pos[...,2]-(axis(new[id(o_)])[1].mean()-1.5))/2.6; tick(o,u,(20.0-y)/2.6+.56,(36,40,52),k); return np.dstack([o,np.minimum(T[...,3],30)]).clip(0,255).astype(np.uint8)
def skin_tex(h,k=1.):
    t=dec(TB[h]).astype(np.float32); c=t[...,:3]; m=(c[...,0]>c[...,2]*1.25)&(lum(c)>70); m[:, 340:]=False; med=np.median(c[m],0); lw=bl(c,45); o=c/np.maximum(lw,1)*(lw**.5*med**.5)*(SK*k/med); t[...,:3]=o; t[...,3]=np.minimum(t[...,3],60); print('skin',med.round()); return t.clip(0,255).astype(np.uint8)
def cloth_tex():
    """left half: headband all the way round (white, folds, mark on the forehead); right half: wristbands (dark)"""
    rng=np.random.RandomState(1); H_,W_=256,2048; n=nd.gaussian_filter(rng.randn(H_,W_),.8); n/=n.std(); v_=np.linspace(-1,1,H_)[:,None]; u=np.linspace(-1,1,1024)[None]; f=np.zeros((H_,1024))      # u: angle / pi (0 = forehead)
    for k,(c,w,a) in enumerate(((-.55,.10,.30),(-.18,.14,.42),(.22,.12,.38),(.6,.10,.30))): y=c*(1-.55*abs(u)**2)+.10*np.sin(u*9+k*2)*(.25+abs(u)); f-=a*np.exp(-((v_-y)/w)**2)*(.10+.90*abs(u)**1.6)
    f=nd.gaussian_filter(f,(2,5)); t=np.zeros((H_,W_,3)); t[:,:1024]=np.array([232,232,235.])*(1+.42*f+.012*n[:,:1024]-.11*abs(v_)**5)[...,None]; t=t.astype(np.float32)
    q=np.zeros((H_,W_,3),np.float32); t[:,1024:]=np.array([42,44,60.])*(1+.09*n[:,1024:]-.25*abs(v_)**6)[...,None]
    X_,Y_=np.meshgrid(np.arange(W_),np.arange(H_)); cx=512+4; pcm=1024/61.; pvm=.94*H_/5.2; tick(t,(X_-cx)/pcm/4.6+.5,(Y_-H_*.50)/pvm/4.6+.56,(22,22,26),X_<1024)
    for c in(1024+256,1536+256): tick(t,(X_-c)/(512/19.)/4.2+.5,(Y_-128)/(H_/10.2)/4.2+.56,(228,230,236),X_>1024)
    return np.dstack([t,np.full((H_,W_),12.)]).clip(0,255).astype(np.uint8)
def band():
    """ring over the skull (RS = the model's), with a thickness"""
    n=96; prof=[(-.02,-.30),(0,.22),(.08,.42),(.25,.52),(.5,.56),(.75,.52),(.93,.38),(1.,.18),(1.02,-.35)]; P=[];U=[];F=[]; Rm=nd.maximum_filter(wrapg(RS,(1.5,1.5)),(3,3),mode=('nearest','wrap')); Rm=wrapg(Rm,(1.5,2.))
    for k in range(n+1):
        a=-np.pi+2*np.pi*k/n; lo,hi=edge(a)
        for t,h in prof: y_=lo+(hi-lo)*t; r=rlook(Rm,ys,np.array([a]),np.array([min(y_,181.)]))[0]+h; P.append([C[0]+r*np.sin(a),y_,C[1]-r*np.cos(a)]); U.append([.5*k/n,.03+.94*(1-np.clip(t,0,1))])
    m=len(prof)
    for k in range(n):
        for j in range(m-1): a,b,c,d=k*m+j,k*m+j+1,(k+1)*m+j,(k+1)*m+j+1; F+=[[a,b,c],[b,d,c]]
    return outw(*map(np.array,(P,U,F)),np.array([0,174,2.2]))
def outw(P,U,F,c):
    N=normals(P,F); o=((N*(P-c)).sum(1)>0).mean()>.5; F=F if o==(WS>0) else F[:,::-1]; return P,(N if o else -N),U,F,[[('B_t\u00eate',1.)]]*len(P)
def knots():
    """tails of the model gathered under the knot, both sides drawn"""
    f=mf[knot]; us=np.unique(f); mp=np.full(len(Mh),-1); mp[us]=np.arange(len(us)); P=Mh[us].copy(); f=mp[f]; t=sm((P[:,1]-166.8)/4.6); P[:,0]*=1-.72*t; P[:,1]+=1.0*t; zr=C[1]+rlook(wrapg(RS,(1.5,2.)),ys,np.full(len(P),np.pi),np.minimum(P[:,1],172.3)); P[:,2]=np.maximum(P[:,2]+.25,(zr+.75)*t+(P[:,2]+.25)*(1-t))
    N=normals(P,f); g=N if (N[:,2]>0).mean()>.5 else -N; f=f if (g is N)==(WS>0) else f[:,::-1]; g=nrm_(.5*g+np.array([0,.1,.6])); U=np.stack([.30+.004*P[:,0],.40+.012*(174.5-P[:,1])],1)
    # the knot itself
    c=np.array([0,172.35,C[1]+rlook(wrapg(RS,(1.5,2.)),ys,np.array([np.pi]),np.array([172.35]))[0]+.55]); q=[];k=[];m,n=9,16
    for i in range(m+1):
        for j in range(n): u,v_=np.pi*i/m,2*np.pi*j/n; e=np.array([np.cos(u),np.sin(u)*np.cos(v_),np.sin(u)*np.sin(v_)]); q.append(c+np.sign(e)*abs(e)**.8*[1.55,1.35,1.0])
    for i in range(m):
        for j in range(n): a,b,d,h=i*n+j,i*n+(j+1)%n,(i+1)*n+j,(i+1)*n+(j+1)%n; k+=[[a,b,d],[b,h,d]]
    q=np.array(q); k=np.array(k); k=k[[len({tuple(np.round(q[i],4)) for i in t})==3 for t in k]]; P2,N2,U2,F2,_=outw(q,np.stack([.30+.008*(q[:,0]),.5+.03*(q[:,1]-172.3)],1),k,c)
    n1=len(P); return np.concatenate([P,P,P2]),np.concatenate([g,-g,N2]),np.concatenate([U,U,U2]),np.concatenate([f,f[:,::-1]+n1,F2+2*n1]),[[('B_tête',1.)]]*(2*n1+len(P2))
def nrm_(v): return v/np.maximum(np.linalg.norm(v,axis=-1,keepdims=True),1e-9)
def strands(H_,W_,seed,s=(7,.9)): r_=np.random.RandomState(seed); n=nd.gaussian_filter(r_.randn(H_,W_),s,mode='wrap')+.6*nd.gaussian_filter(r_.randn(H_,W_),(s[0]*2,s[1]*2.2),mode='wrap')*2; return n/n.std()
# ---- face: the picture itself on the front, its tone carried round to the sides, painted short hair
PXC=945.
def picx(x): s_=np.sign(x); a=abs(x); return PXC+s_*np.interp(a,[0,3.0,5.2,7.2,9],[0,25.2,41,53,62])
def picy(y): return np.interp(-y,[-184,-178,-175.2,-172.1,-170.75,-166.6,-163.9,-158.5,-156],[64,88,109,132.2,142.9,175.2,197,239,258])
def face_tex():
    W_,H_=1024,512; e=TB[VS['tex']]; src=dec(e).astype(np.float32); T=cv2.resize(src,(W_,H_),interpolation=cv2.INTER_CUBIC).clip(0,255); al=T[...,3]; T=T[...,:3]; pos,nr,cov=raster(VS,W_,H_,Pv); org,_,_=raster(VS,W_,H_); x,y,z=np.moveaxis(pos,2,0); a=np.arctan2(x,2.2-z); l=lum(T)
    nr=np.stack([bl(nr[...,k],2) for k in range(3)],-1); earT=(np.arange(W_)[None]<W_*.085)&(np.arange(H_)[:,None]<H_*.30)&cov
    # picture: eyes painted over with skin, enlarged
    X0,Y0,X1,Y1=860,30,1032,270; A=rgb[Y0:Y1,X0:X1].copy(); gy,gx=np.mgrid[Y0:Y1,X0:X1]; eyeM=np.zeros(gx.shape,bool)
    for ex in(920,970.4): eyeM|=((gx-ex)/12.)**2+((gy-143)/5.6)**2<1
    A=cv2.inpaint(A.clip(0,255).astype(np.uint8),eyeM.astype(np.uint8)*255,5,cv2.INPAINT_TELEA).astype(np.float32)
    # skin area of the picture: inside the outline, no hair, no ears; spread outwards row by row
    hw=np.interp(gy,[112,118,125,132,143,160,180,197,210,222,232,239],[20,33,39,42,43.5,45,45.5,43,38,29,17,5]); ok=(abs(gx-PXC)<hw)&(gy>113+.012*(gx-PXC)**2)&(gy<238); A=np.where(ok[...,None],A,fillout(A,ok)); far=bl(A,7); w_=bl(ok.astype(np.float32),2.5)[...,None]; w_=np.clip(w_*2-1,0,1); A=A*w_+far*(1-w_)
    lo=bl(A,24); tone=SK/np.median(lo[ok],0); A=A*(np.median(lum(lo)[ok])/np.maximum(lum(lo),20))[...,None]**.42*(tone/tone.mean())**.5*1.09
    k=5; A4=cv2.resize(A,None,fx=k,fy=k,interpolation=cv2.INTER_CUBIC); A4=np.clip(A4+.55*(A4-bl(A4,5)),0,255); px,py=picx(x),picy(y); R=samp(A4,(px-X0)*k+k/2-.5,(py-Y0)*k+k/2-.5)
    front=(x**2>=0)&(z<5)&(nr[...,2]<.35)&~earT
    # native detail: pores, lids, lips crease
    d=np.clip(l/np.maximum(bl(l,5),1),.75,1.25); lid=np.exp(-(((abs(x)-3.0)/2.0)**2+((y-EYE)/.62)**2)**2); lc=T/np.maximum(np.median(T[(lid>.7)&cov],0),1); lidc=SK*.86*np.clip(lc,.35,1.25); X=R*(1+.45*(d-1))[...,None]; X=X*(1-lid[...,None]*.85)+lidc*lid[...,None]*.85
    line=np.exp(-((y-(EYE+.62-.10*(abs(x)-3)**2))/.13)**2)*sm((1.75-abs(abs(x)-3.0))/.4)*(z<-2); X*=(1-.45*line)[...,None]
    # sides, neck, ears: skin tone with the game's own detail
    dk=sm((105-bl(l,3))/25); d=d*(1-dk)+dk; N_=SK*np.clip(d,.85,1.15)[...,None]; ws=sm((1.12-abs(a))/.5)*front; ws=bl(ws,2)[...,None]; side=samp(bl(A,7),PXC+np.sign(x)*33-X0,py-Y0)*np.array([1.0,1.0,1.0]); side=side*(1+.6*(d-1))[...,None]; ns=sm((abs(a)-1.7)/.5)[...,None]; side=side*(1-ns)+N_*.95*ns
    X=X*ws+side*(1-ws); aa=np.degrees(abs(a)); jaw=np.interp(aa,[0,25,45,65,85,100],[158.2,159.0,160.3,162.0,164.6,166.2]); stub=.26*sm((np.interp(aa,[30,60,90],[164,166.5,170])-y)/2.5)*sm((aa-30)/20)*sm((100-aa)/12); X*=(1-stub)[...,None]; neck=bl(np.maximum(sm((jaw-y)/1.3),sm((-nr[...,1]-.45)/.3)*(y<jaw+1.5)*(z>-7.5)),2)[...,None]; nk=N_*np.array([.90,.88,.87]); nk=nk*(1-.16*sm((y-157.)/2.5)*sm((7-z)/9))[...,None]; X=X*(1-neck)+nk*neck
    e_=T/np.maximum(np.median(T[earT&cov],0),1); X=np.where(earT[...,None],SK*.97*np.clip(e_,.4,1.25),X)
    r_,c_=np.mgrid[:H_,:W_]; isl=(c_<W_*.085)&(r_<H_*.47); T_=T/np.maximum(np.median(T[isl&(l>70)],0),1); X=np.where((isl&~earT)[...,None],SK*.95*np.clip(T_,.15,1.25),X)
    under=(abs(x)<2.3)&(z<-6.)&(r_>H_*.30)&isl; X=np.where(under[...,None],np.array([118.,74.,57.])*np.clip(T_,.45,1.2),X)      # under the nose
    # hair: dark short hair fading into the skin at the edges
    n=strands(H_,W_,3,(5,.8)); soft=np.interp(aa,[0,50,75,95,130,180],[.35,.5,.7,.8,1.3,1.8]); hm_=sm((y-hairline(a)+.35*soft*n*.5)/soft+.5); hm_=np.where(isl|(abs(x)>7.15)&(y<np.where(c_>W_*.5,171.3,172.9))&(z>1.5)&(z<4.6),0,hm_); hm_=np.where(y<162,0,hm_); H=HAIR*(1+.20*n)[...,None].clip(.5,1.9); scalp=np.interp(aa,[0,90,140,180],[1.,.97,.93,.9]); hm_=hm_*scalp; X=X*(1-hm_[...,None])+H*hm_[...,None]
    al=np.minimum(al,42)*(1-hm_)+8*hm_; print('face',np.median(X[(ws[...,0]>.9)&cov],0).round(),'neck',np.median(X[(neck[...,0]>.9)&cov],0).round()); return np.dstack([X,al]).clip(0,255).astype(np.uint8)
def hair_uv(P): r,a=polar(P,C); th=np.arctan2(np.hypot(P[:,0],P[:,2]-3),P[:,1]-168.); return a,th
def hair_tex():
    H_,W_=512,512; n=strands(H_,W_,5,(1.6,5)); m=strands(H_,W_,8,(5,14)); Y_,X_=np.mgrid[:H_,:W_].astype(np.float32); w=lambda q:cv2.remap(q.astype(np.float32),X_,(Y_+7*np.sin(X_*2*np.pi*9/W_+2.5*np.sin(Y_*2*np.pi*4/H_)))%H_,cv2.INTER_LINEAR); n,m=w(n),w(m); return np.dstack([(HAIR*1.05)*(1+.20*n+.14*m)[...,None].clip(.45,2.4),np.full((H_,W_),9.)]).clip(0,255).astype(np.uint8)
def wrist(s_):
    q='_G_' if s_>0 else '_D_'; A_=[o for o in L0 if ('BRS' in o['name'] or 'MIN' in o['name']) and q in o['name']]; Pa=np.concatenate([o['P'] for o in A_]); Ia=sum([o['I'] for o in A_],[]); P=[];U=[];F=[];n=24; st=[(59.8,-.25),(59.9,.60),(60.8,.68),(64.4,.62),(68,.60),(69.2,.52),(69.9,.32),(70.0,-.3)]
    for t,h in st:
        c=Pa[abs(abs(Pa[:,0])-np.clip(t,60,69.5))<1.6][:,1:]; mid=(c.min(0)+c.max(0))/2; ra=(c.max(0)-c.min(0))/2
        for k in range(n+1): a=2*np.pi*k/n; P.append([s_*t,mid[0]+(ra[0]+h)*np.cos(a),mid[1]-(ra[1]+h)*np.sin(a)]); U.append([(.505 if s_<0 else .755)+.24*k/n,.04+.92*(t-59.8)/10.2])
    for i in range(len(st)-1):
        for k in range(n): a,b,c,d=i*(n+1)+k,i*(n+1)+k+1,(i+1)*(n+1)+k,(i+1)*(n+1)+k+1; F+=[[a,b,c],[b,d,c]]
    P,U,F=map(np.array,(P,U,F)); N=normals(P,F); o=((N*(P-[s_*65,151,5.4])).sum(1)>0).mean()>.5
    if o!=(WS>0): F=F[:,::-1]
    N=N if o else -N; tr=cKDTree(Pa); I=[]
    for p in P:
        d,i=tr.query(p,k=6); w={}
        for a,b in zip(1/(d+.2),i):
            for bn,x in Ia[b]: w[bn]=w.get(bn,0)+a*x
        o=sorted(w.items(),key=lambda x:-x[1])[:3]; t=sum(x for _,x in o); I.append([(b,x/t) for b,x in o])
    return P,N,U,F,I
def enc(t):
    """DXT5, colour and alpha reduced apart"""
    h,w=t.shape[:2]; n=1; d=b''
    assert h&(h-1)==0==w&(w-1),(w,h)                 # other sizes: the game draws the object with whatever texture was set before
    while (w>>n) or (h>>n): n+=1
    c,a=Image.fromarray(t[...,:3]),Image.fromarray(t[...,3])
    for k in range(n): z=(max(1,w>>k),max(1,h>>k)); d+=encode_dxt5(Image.fromarray(np.dstack([np.asarray(c.resize(z,Image.BOX)),np.asarray(a.resize(z,Image.BOX))])))
    return d,n
def main():
    T0=pick('JMB_D')['o']; sign=cv.strip_sign(T0); H=lambda q:crc(TAG+q); HC,HP=H('/cloth'),H('/pelo')
    def mk(name,P,N,U,F,I,h):
        us=np.unique(F); mp=np.full(len(P),-1); mp[us]=np.arange(len(us)); vs=[]
        for i in us: w=sorted(I[i],key=lambda q:-q[1])[:4]; s_=sum(x for _,x in w); vs.append((tuple(P[i]),tuple(N[i]),tuple(U[i]),tuple((b,float(x/s_)) for b,x in w)))
        ts=[tuple(int(x) for x in t) for t in mp[F] if len(set(t))==3]; print(name,len(vs),len(ts)); return cv.build_object('%s_%s'%(TAG,name),T0,h,vs,ts,sign)
    a,th=hair_uv(Hp); Fh=hairF; uv=np.stack([th/1.75,a/(2*np.pi)*3],1); Pc=Hp[Fh].reshape(-1,3); Nc=hn[Fh].reshape(-1,3); Uc=uv[Fh].copy(); d=Uc[:,:,1]-Uc[:,:1,1]; Uc[:,:,1]-=np.round(d/3)*3; Uc[:,:,1]-=np.floor(Uc[:,:,1].min(1,keepdims=True)); Uc=Uc.reshape(-1,2); key={}; ix=np.array([key.setdefault((*np.round(p,3),*np.round(u,4)),len(key)) for p,u in zip(Pc,Uc)]); first=np.unique(ix,return_index=True)[1]
    mine=[mk('pelo',Pc[first],Nc[first],Uc[first],ix.reshape(-1,3),[[('B_tête',1.)]]*len(first),HP)]+[mk('muneq_'+q,*wrist(s_),HC) for s_,q in((-1,'D'),(1,'G'))]+[mk('vincha',*band(),HC),mk('nudo',*knots(),HC)]
    skin=pick('BRS_D')['tex']; rep={VS['tex']:H('/face'),SH['tex']:H('/shirt'),SO['tex']:H('/short'),skin:H('/skin'),pick('NED')['tex']:H('/lace'),pick('CHS')['tex']:H('/shoe'),pick('CHT')['tex']:H('/sock')}
    texs={H('/face'):face_tex(),H('/shirt'):shirt_tex(),H('/short'):shorts_tex(),H('/skin'):skin_tex(skin),H('/lace'):lace_tex(),H('/shoe'):shoe_tex(),H('/sock'):sock_tex(),HC:cloth_tex(),HP:hair_tex()}
    for h,t in texs.items(): nm=next(n for n in('face','shirt','short','skin','lace','shoe','sock','cloth','pelo') if H('/'+n)==h); Image.fromarray(t).save(OUT+'/%s.png'%nm); Image.fromarray(t[...,:3]).save(OUT+'/rgb_%s.png'%nm)
    ents=[]
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(6) as ex: coded=list(ex.map(enc,texs.values()))
    for (k,t),(d,mi) in zip(texs.items(),coded): ents.append(dict(type=0x10000001,hash=k,w=t.shape[1],h=t.shape[0],bpp=8,mips=mi,extra=[0,0],data=d))
    smp=unpack('Sampras00'); st={e['hash']:e for e in read_texpak(open(smp+'/Tex.pak','rb').read())}; allT={e['hash']:e for e in read_texpak(open(BL+'/Tex.pak','rb').read())}; ents.append(st[cv.SPHERE]); have={e['hash'] for e in ents}
    for lod in('00','01'):
        ob=[]
        for o in L0:
            if o['kind']==0x79 and len(o['P'])>2000 or 'raquette' in o['name']: continue                 # his hair; racket below
            q=copy.deepcopy(o['o'])
            if id(o) in new:
                P=new[id(o)]; b0=0; vb=[]
                for f_,c,d in q['vb']: a_=np.frombuffer(d,np.float32).reshape(c,-1).copy(); a_[:,:3]=P[b0:b0+c]; a_[:,3:6]=newN[id(o)][b0:b0+c] if id(o) in newN else a_[:,3:6]; b0+=c; vb.append((f_,c,a_.tobytes()))
                q['vb']=vb
            q['mesh']['tex']=[(rep.get(a_,a_),b) for a_,b in q['mesh']['tex']]; ob.append(q)
        ob+=copy.deepcopy(mine)+[copy.deepcopy(o) for o in read_ooo(open(BL+'/PlayerLod%s.ooo'%lod,'rb').read())['objs'] if b'raquette' in o['mesh']['name'].lower()]; seen=set()
        for o in ob:
            for h,_ in o['mesh']['tex']:
                if h not in have: ents.append(allT[h]); have.add(h)
            if '7e' in o:
                nw=[]
                for x_ in o['7e']: nw.append(x_[:16]+struct.pack('<I',int(x_[:4] in seen))); seen.add(x_[:4])
                o['7e']=nw
        d=write_ooo({'total':1,'objs':ob,'end':0}); open(OUT+'/PlayerLod%s.ooo'%lod,'wb').write(d); read_ooo(d); print('lod',lod,len(d),len(ob),'objects')
    tp=write_texpak(ents); open(OUT+'/Tex.pak','wb').write(tp); print('Tex.pak',len(tp))
if __name__=='__main__': main()
