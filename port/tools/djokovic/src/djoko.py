# Novak Djokovic: the game's own polo-shirt body (Robredo: jointed head, collar, hands) fitted to the user's 3D model and painted from
# the user's picture; the hair is the model's own mesh.   python port\tools\djokovic\src\djoko.py <S> [2026]   -> S\out, S\out26
# 2026 = Djoko 2026: green shirt (colour of the user's picture), navy shorts, white shoes and wristbands; other texture and object names,
# because both can be on court together.
from base import *
import copy
from scipy.spatial import cKDTree
from collections import Counter
import convert as cv, strip; cv.stripify=strip.stripify
from tex import encode_dxt5
os.makedirs(OUT,exist_ok=True); TAG='Djk26' if V26 else 'Djoko'
BL=unpack('Robredo00'); L0,TB=objs(BL+'/PlayerLod00.ooo',BL+'/Tex.pak')
pick=lambda s,n=None:next(o for o in L0 if s in o['name'] and (n is None or len(o['P'])==n))
rgb=np.asarray(Image.open('Djoko/Djoko imagen.png').convert('RGB')).astype(np.float32)
lum=lambda a:a[...,:3]@np.array([.3,.59,.11],np.float32); bl=lambda a,s:cv2.GaussianBlur(np.asarray(a,np.float32),(0,0),s)
SK=np.array([187.,125.,92.]); RED=np.array([190.,27.,33.]); HAIR=np.array([31.,25.,21.]); GREEN=np.array([28.,172.,88.]); NAVY=np.array([21.,28.,58.])
# ---- picture <-> body (cm, front = -z, his right = -x): scale found by matching the outline of the model with the picture (97 %)
K=183.2; FR=(949.9,1441.7/K,1470.8,1426./K); BK=(1718.,1443.7/K,1476.9,1435.6/K); EYE=170.75; HX=-.56                  # HX: the head is off centre in the picture
v,mf=model(); M=v*K*[1,1,-1]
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
VS=pick('VSG'); C=(0.,2.2); Mh=M.copy(); Mh[:,0]-=HX*sm((M[:,1]-138)/14); cen=Mh[mf].mean(1); headf=(cen[:,1]>156)
def lift(P):
    """features to the heights of the picture (chin lower, brows a little lower)"""
    Q=P.copy(); w=sm((3.5-P[:,2])/4)*sm((P[:,1]-154)/3); Q[:,1]+=w*(np.interp(P[:,1],[156,160.2,163.3,164.45,166.7,170.75,172.4,178],[-.7,-1.0,-.25,-.10,-.15,0,-.25,0])); return Q
Ph=lift(VS['P']); ys=np.arange(156,184,.3); n_=120; ear=lambda P:(abs(P[:,0])>7.25)&(P[:,1]>164.5)&(P[:,1]<172.8)&(P[:,2]>-1.5)&(P[:,2]<8)
earV=ear(Ph); RV=radmap(Ph,VS['F'][~earV[VS['F']].any(1)],C,ys,n_,12); fh=mf[headf]; fh=fh[~ear(Mh)[fh].any(1)]
an=(np.arange(n_)/n_*2-1)*np.pi; ref=(abs(abs(an)-.33)<.16)[None]&(abs(ys-EYE)<.9)[:,None]; dz=0.
for _ in range(5):
    Q=Mh.copy(); Q[:,2]+=dz; RT=radmap(Q,fh,C,ys,n_,12); dz+=float(np.median((RT-RV)[ref]))
Mh[:,2]+=dz; RT=radmap(Mh,fh,C,ys,n_,12); D=RT-RV; print('head depth shift',round(dz,2),'difference cm',np.percentile(D[abs(ys-168)<9],[2,25,50,75,98]).round(2)); D=np.maximum(D,-2.2+1.5*(sm((np.degrees(abs(an))-95)/25)[None]*sm((171.5-ys)/6)[:,None])); D=wrapg(np.clip(D,-2.2,2.2),(2.0,1.1))
r,a=polar(Ph,C); y=Ph[:,1]; w=sm((y-157.2)/2.2)*(r>4.6); eye=sm(1.75-np.hypot((abs(Ph[:,0])-3.0)/1.75,(y-EYE)/1.0)); mouth=.55*sm(1.6-np.hypot(Ph[:,0]/2.9,(y-164.4)/1.0)); g=1+w*(1-eye)*(1-mouth)*rlook(D,ys,a,y)/np.maximum(r,1)
Pv=Ph.copy(); Pv[:,0]*=g; Pv[:,2]=C[1]+(Ph[:,2]-C[1])*g
BACK=[8.6,8.9,9.8,10.9,11.6,11.9]
# nose: the model's profile (tip and bridge) is already in D; nothing inside the skull may cross the hair
def hairline(a): return np.interp(np.degrees(abs(a)),[0,30,45,54,62,69,75,80,87,90,94,100,112,121,130,142,155,180],[176.6,176.6,176.4,175.7,174.4,172.6,170.6,168.7,168.3,169.5,171.2,171.6,170.2,167.8,166.0,164.9,164.3,163.8])
def capline(a): return np.interp(np.degrees(abs(a)),[0,48,60,80,130,180],[177.1,176.9,176.2,175.4,174.2,172.6])
q=(abs(cm0:=np.degrees(an))>168); print('back radius: model',[(round(float(ys[k]),1),round(float(RT[k][q].mean()),1)) for k in range(8,58,7)],'game',[round(float(RV[k][q].mean()),1) for k in range(8,58,7)])
RS=np.array(RT); r,a=polar(Pv,C); under=(Pv[:,1]>capline(a)+.7); tgt=rlook(wrapg(RS,(1,1)),ys,a,np.minimum(Pv[:,1],181))-.45; g=np.where(under&(r>1),np.minimum(1,tgt/np.maximum(r,.3)),1); Pv[:,0]*=g; Pv[:,2]=C[1]+(Pv[:,2]-C[1])*g; Pv[:,1]=np.where(under,np.minimum(Pv[:,1],181.6),Pv[:,1]); new[id(VS)]=Pv
r,a=polar(Pv,C); back=sm((abs(a)-1.9)/.5)*sm((Pv[:,1]-160.5)/2)*(1-under)*(abs(Pv[:,0])<7.5); lim=np.interp(Pv[:,1],[158,163,166,169,172,174],BACK); g=np.where(r>lim,1+(lim/np.maximum(r,1)-1)*back,1); Pv[:,0]*=g; Pv[:,2]=C[1]+(Pv[:,2]-C[1])*g
Nv=normals(Pv,VS['F'],2); s=np.sign((Nv*VS['N']).sum()); Nv*=s; k=(Nv*VS['N']).sum(1)<.2; Nv[k]=VS['N'][k]; newN[id(VS)]=Nv; print('normals kept',k.sum(),'of',len(k),'sign',s); WS=s
# hair: the crown of the model itself, weightless on the head bone
cm=Mh[mf].mean(1); rc,ac=polar(cm,C); hairF=mf[(cm[:,1]>capline(ac))&(cm[:,1]>170)]; Hp=Mh.copy(); r,a=polar(Hp,C); e=sm((Hp[:,1]-capline(a)-.1)/.7); rs=rlook(wrapg(RS,(1,1)),ys,a,Hp[:,1]); low=(Hp[:,1]<179); g=np.where(low,(r*e+np.minimum(r,rs-.12)*(1-e)+.10*e)/np.maximum(r,.3),1); Hp[:,0]*=g; Hp[:,2]=C[1]+(Hp[:,2]-C[1])*g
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
yt=np.arange(100,127,2.); A_=widths(M,trunk[(fc[~armM[mf].any(1)][:,1]>93)],yt); sf=SH['F'][(abs(SH['P'][SH['F']][:,:,0])<26).all(1)]; B_=widths(SH['P'],sf,yt); A_[:,2]=np.interp(yt,[97,104,112,120,126],[18.9,18.3,17.7,17.3,17.2]); rx=nd.gaussian_filter1d(A_[:,2]/B_[:,2],1.5,mode='nearest'); rz=nd.gaussian_filter1d(A_[:,3]/B_[:,3],1.2,mode='nearest'); print('shirt width ratio',rx.round(2)[::3],'depth',rz.round(2)[::3])
rx,rz=np.clip(rx,.88,1.08),np.clip(rz,.86,1.08); P=SH['P'].copy(); f=1-sm((P[:,1]-112)/15); gx=1+(np.interp(P[:,1],yt,rx)-1)*f; gz=1+(np.interp(P[:,1],yt,rz)-1)*f; zc=np.interp(P[:,1],yt,B_[:,1]); P[:,0]*=gx; P[:,2]=zc+(P[:,2]-zc)*gz; new[id(SH)]=P
shz=lambda y:np.interp(y,yt,B_[:,1]); topx=float(np.interp(100,yt,rx)); topz=float(np.interp(100,yt,rz))
def limb(names,ysl,mlo,mhi,lim):
    """both legs: half widths of the model / of the game body, by height"""
    res=[]
    for s_,q in((-1,'D'),(1,'G')):
        fm=mf[(np.sign(fc[:,0])==s_)&(fc[:,1]>mlo)&(fc[:,1]<mhi)&(abs(fc[:,0])<20.5)]; P=[];F=[];o=0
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
        P=o['P'].copy(); t=np.clip((P[:,1]-10)/9.4,0,1); P[:,1]+=5.0*t; cx,cz=axis(P); q=[p for p in L0 if 'JMB' in p['name'] and p['name'][10]==o['name'][10]][0]; lg=legfit(q['P'],False); k=P[:,1]>17.5
        ax_=np.stack(axis(lg),1); L_=lg.copy(); L_[:,[0,2]]-=ax_; Rl=radmap(L_,q['F'],(0,0),np.arange(18,30.),24,8); r=np.hypot(P[:,0]-cx,P[:,2]-cz); rl=rlook(Rl,np.arange(18,30.),np.arctan2(P[:,0]-cx,-(P[:,2]-cz)),np.maximum(P[:,1],18.)); g=np.where(k,np.maximum(r,rl+.55)/r,1); g=1+(g-1)*sm((P[:,1]-16.5)/2.5); P[:,0]=cx+(P[:,0]-cx)*g; P[:,2]=cz+(P[:,2]-cz)*g; new[id(o)]=P
ys2=np.arange(60,96,2.); s2=[]
P=SO['P'].copy(); R1=widths(M,mf[(fc[:,1]>56)&(fc[:,1]<98)&(abs(fc[:,0])<20.6)&~(armM[mf].any(1)&(abs(fc[:,0])>19.5))],ys2); R2=widths(SO['P'],SO['F'],ys2); R1[:,2]=np.interp(ys2,[62.3,68.3,81.7,95.2],[22.2,21.7,19.9,17.9]); R1[:,3]=np.where(ys2<66,R1[ys2>=66][0,3]/R2[ys2>=66][0,3]*R2[:,3],R1[:,3]); r2=np.clip(nd.gaussian_filter1d(R1[:,2:]/np.maximum(R2[:,2:],1),1.5,axis=0,mode='nearest'),.88,1.08); print('shorts ratio x',r2[::4,0].round(2),'z',r2[::4,1].round(2))
f=sm((96-P[:,1])/8)[:,None]; g=1+(np.stack([np.interp(P[:,1],ys2,r2[:,k]) for k in(0,1)],1)-1)*f; up=sm((P[:,1]-90)/8); zc=np.interp(P[:,1],ys2,R2[:,1]); P[:,0]*=g[:,0]*(1-up*(1-min(topx,1.))); P[:,2]=zc+(P[:,2]-zc)*g[:,1]*(1-up*(1-min(topz,1.))); new[id(SO)]=P
# ------------------------------------------------ textures
def native(o,k=2): e=TB[o['tex']]; return cv2.resize(dec(e).astype(np.float32),(e['w']*k,e['h']*k),interpolation=cv2.INTER_CUBIC).clip(0,255)
def plate(cf,mask_col):
    """front / back picture spread beyond the outline of the garment"""
    m=nd.binary_erosion(nd.binary_opening(mask_col,iterations=1),iterations=3); l,n=nd.label(m); m=l==1+np.argmax(nd.sum(m,l,range(1,n+1))); return fillout(cf,m),m
def croc(box,bgcol,white):
    """badge cut out of the picture: colour and opacity"""
    c=rgb[box[1]:box[3],box[0]:box[2]]; bg=np.median(np.concatenate([c[0],c[-1],c[:,0],c[:,-1]]),0); d=np.linalg.norm(c-bg,axis=2); c4=cv2.resize(c,None,fx=6,fy=6,interpolation=cv2.INTER_CUBIC).clip(0,255); d4=cv2.resize(d,None,fx=6,fy=6,interpolation=cv2.INTER_CUBIC); a=sm((d4-38)/45); l,n=nd.label(a>.4); a=a*(bl((l==1+np.argmax(nd.sum(a>.4,l,range(1,n+1)))).astype(np.float32),1.5)>.05); a=np.maximum(a,nd.binary_fill_holes(a>.5))
    if V26: g=sm((c4[...,1]-c4[...,2]-4)/14)[...,None]; c4=c4*(1-g)+c4*np.array([.50,.62,.75])*g      # dark crocodile, as on the green shirt
    return c4,bl(a,1.)
def stamp(T,badge,U_,V_,keep):
    c,a=badge; h,w=a.shape; k=(U_>=0)&(U_<=1)&(V_>=0)&(V_<=1)&keep; m=(cv2.remap(a,(U_*(w-1)).astype(np.float32),(V_*(h-1)).astype(np.float32),cv2.INTER_AREA)*k)[...,None]; q=cv2.remap(c,(U_*(w-1)).astype(np.float32),(V_*(h-1)).astype(np.float32),cv2.INTER_LINEAR); T[:]=T*(1-m)+q*m
CB=(998,350,1044,380); CS=(777,940,808,968); chest,short_=croc(CB,None,1),croc(CS,None,0)
def shirt_tex():
    T=native(SH); H_,W_=T.shape[:2]; pos,nr,cov=raster(SH,W_,H_,new[id(SH)]); p0,_,_=raster(SH,W_,H_); x,y,z=np.moveaxis(pos,2,0); l=lum(T); al=T[...,3]
    # black bars, badge and zip of the original out
    lc=cv2.morphologyEx(l,cv2.MORPH_CLOSE,cv2.getStructuringElement(cv2.MORPH_ELLIPSE,(17,17))); q=bl(((abs(x)>17)&(y>146)).astype(np.float32),3); l=l*(1-q)+bl(lc,7)*q
    m=cov&((l<bl(np.where(l>110,l,200),14)*.80)&(l<150)|(l<115)); m=nd.binary_dilation(nd.binary_opening(m,iterations=1),iterations=6); l=fillout(l,cov&~m); w_=bl(m.astype(np.float32),2); l=l*(1-w_)+bl(l,9)*w_
    d=np.clip(l/np.maximum(bl(l,40),1),.6,1.35)**1.5; N_=RED*np.clip(d,.45,1.3)[...,None]
    isred=(rgb[...,0]>rgb[...,1]*2.2)&(rgb[...,0]>70)
    def pl(cx,x0,x1,y0,y1):
        c=rgb[y0:y1,x0:x1]; k=isred[y0:y1,x0:x1]; k=nd.binary_fill_holes(nd.binary_closing(k,iterations=2)); f,q=plate(c,k); return f,q
    c=rgb[CB[1]-4:CB[3]+4,CB[0]-4:CB[2]+4]; save=c.copy(); c[:]=cv2.inpaint(c.astype(np.uint8),cv2.rectangle(np.zeros(c.shape[:2],np.uint8),(2,2),(c.shape[1]-3,c.shape[0]-3),255,-1),4,cv2.INPAINT_TELEA)
    F_,mF=pl(949,780,1115,235,740); B_,mB=pl(1718,1555,1885,215,740)
    pf=(FR[0]+FR[1]*(x+HX*sm((y-138)/14))-780,FR[2]-FR[3]*y-235); pb=(BK[0]-BK[1]*x-1555,BK[2]-BK[3]*y-215)
    def flat(c,q,k=.62):
        """the picture's own light softened: folds and seams stay"""
        med=np.median(c[q],0); w=bl(q.astype(np.float32),26); lo=bl(c*q[...,None],26)/np.maximum(w,1e-3)[...,None]; o=c*(np.median(lum(c)[q])/np.maximum(lum(lo),1))[...,None]**k; return o*(RED/np.median(o[q],0))
    f_,b_=samp(flat(F_,mF),*pf),samp(flat(B_,mB),*pb); f_=np.clip(f_+.6*(f_-bl(f_,3)),0,255)
    inF=sm((samp(nd.distance_transform_edt(mF).astype(np.float32),*pf)-3)/9); inB=sm((samp(nd.distance_transform_edt(mB).astype(np.float32),*pb)-3)/9)
    seam=16.5-6.5*sm((y-128)/20)                                     # the raglan seams, sleeves and collar stay the game's
    body=sm((seam-abs(x))/3.)*(1-sm((y-149.5)/2.)); wf=body*inF*sm((-nr[...,2]-.15)/.4)*(z<7); wb=body*inB*sm((nr[...,2]-.15)/.4)*(z>4); rest=.45+.55*np.clip(d,.5,1.2)
    T3=N_*(1-(wf+wb)[...,None])+(f_*wf[...,None]+b_*wb[...,None])*rest[...,None]**.5; isl=(p0[...,1]>150.5)&(abs(x)<13)                       # collar
    if V26: k=(lum(T3)/lum(RED))[...,None]; hi=np.array([110.,222.,155.]); T3=np.where(k<=1,GREEN*np.minimum(k,1)**1.05,GREEN+(hi-GREEN)*np.clip(k-1,0,1))   # shadows and light of the red one
    rgb[CB[1]-4:CB[3]+4,CB[0]-4:CB[2]+4]=save; T3=fillout(T3,cov); keep=(nr[...,2]<-.1)&(z<6)
    # badge drawn from the picture at full sharpness
    bx=lambda b:((b[0]-FR[0])/FR[1]-HX,(b[2]-FR[0])/FR[1]-HX,(FR[2]-b[1])/FR[3],(FR[2]-b[3])/FR[3]); a,b,c,e=bx(CB); stamp(T3,chest,(x-a)/(b-a),(c-y)/(c-e),keep&(x>0)&(wf>-1))
    alp=np.clip(np.where(m,np.median(al[cov]),al),0,54); print('shirt',np.median(T3[cov],0).round()); return np.dstack([T3,np.where(cov,alp,30)]).clip(0,255).astype(np.uint8)
def shorts_tex():
    T=native(SO); H_,W_=T.shape[:2]; pos,nr,cov=raster(SO,W_,H_,new[id(SO)]); x,y,z=np.moveaxis(pos,2,0); l=lum(T); al=T[...,3]
    m=(l<bl(l,30)*.62)|(l<95); m=nd.binary_dilation(m,iterations=5); l=cv2.inpaint(l.clip(0,255).astype(np.uint8),m.astype(np.uint8)*255,11,cv2.INPAINT_TELEA).astype(np.float32); med=np.median(l[cov]); l=l*(214/med)**1.0
    a=np.clip(l,60,244); T3=a[...,None]*np.array([1.0,.995,1.0]); badge=short_
    if V26: k=(a/214)[...,None]; T3=NAVY*k**1.3+14*np.clip(k-1,0,1); badge=chest
    bx=((CS[0]-FR[0])/FR[1],(CS[2]-FR[0])/FR[1],(FR[2]-CS[1])/FR[3],(FR[2]-CS[3])/FR[3]); k=(z<2)&(x<0)&(nr[...,2]<0)
    # by arc length around the thigh, a little larger than in the picture (seen at an angle there)
    q=k&cov&(abs(y-(bx[2]+bx[3])/2)<1.5); xl=x[q].min(); u=(x-(xl+1.2))/4.6; h=(bx[2]-bx[3])*1.15; yc=(bx[2]+bx[3])/2+1.; stamp(T3,badge,u,(yc+h/2-y)/h,k); print('shorts edge',round(float(xl),1),'badge height',round(float(yc),1)); return np.dstack([T3,np.minimum(al,45)]).clip(0,255).astype(np.uint8)
def shoe_tex():
    T=native(pick('CHS')); c=T[...,:3]; l=lum(c); h=cv2.cvtColor(c.astype(np.uint8),cv2.COLOR_RGB2HSV).astype(np.float32); H_,W_=l.shape; yy,xx=np.mgrid[:H_,:W_]; yy=yy/H_;xx=xx/W_
    hb=(xx>.80)&(xx<.93)&(yy>.05)&(yy<.27); l=np.where(bl(hb.astype(np.float32),2)>.5,bl(l,9),l)
    blue=sm((c[...,2]-c[...,0]-13)/14); blue=np.maximum(blue,sm(bl(hb.astype(np.float32),3)*2-.5)*bl(blue,9)*1.3).clip(0,1); blue=bl(blue,1.0); sole=(yy>.60)&(xx<.76); k=l/np.maximum(np.median(l[(blue>.6)]),1)
    white=np.clip(l*1.10+12,0,246)[...,None]*np.array([1.,.995,.99]); red=np.array([196,30,38.])*np.clip(.55+.5*k,.5,1.35)[...,None]; o=white*(1-blue[...,None])+red*blue[...,None]
    t=np.clip(l/110,.25,1.5)[...,None]; o=np.where(sole[...,None]&(l<205)[...,None],np.array([176,28,36.])*(.45+.55*t),o)
    pos,_,cov=raster(pick('CHS'),W_,H_); toe=sm((-pos[...,2]-9)/5); s_=sm((1.0+.9*toe-pos[...,1])/.35)*cov*(yy<.6); s_=bl(s_,.8)[...,None]; o=o*(1-s_)+np.array([186,30,38.])*np.clip(.6+.4*l/np.median(l),.6,1.15)[...,None]*s_
    if V26: q=np.clip(l*1.10+12,0,246); q=np.where(blue>.02,q*(1-blue)+blue*np.clip(212*(.45+.55*k),120,240),q); q=np.where(sole&(l<205),232*(.62+.38*np.clip(l/110,.25,1.1)),q); q=q*(1-s_[...,0])+s_[...,0]*226; q=246-(246-q)*.72; o=q[...,None]*np.array([1.,.998,.995])
    return np.dstack([o,T[...,3]]).clip(0,255).astype(np.uint8)
def sock_tex():
    o_=next(o for o in L0 if 'CHT_G' in o['name']); T=native(o_,4); H_,W_=T.shape[:2]; pos,_,cov=raster(o_,W_,H_,new[id(o_)]); y=pos[...,1]; X=np.arange(W_)[None]; n=strands(H_,W_,4,(1.2,.7)); l=226*(1+.030*np.sin(X/W_*2*np.pi*58)+.016*n)*(1-.07*np.exp(-((y-22.3)/.16)**2)-.05*np.exp(-((y-21.7)/.12)**2)); o=l[...,None]*np.ones(3)
    k=cov&(pos[...,0]>axis(new[id(o_)])[0].mean()); u=(pos[...,2]-(axis(new[id(o_)])[1].mean()-1.5))/2.6; stamp(o,short_,u,(20.9-y)/2.3,k); return np.dstack([o,np.minimum(T[...,3],30)]).clip(0,255).astype(np.uint8)
def skin_tex(h,k=1.):
    t=dec(TB[h]).astype(np.float32); c=t[...,:3]; m=(c[...,0]>c[...,2]*1.25)&(lum(c)>70); m[:, 340:]=False; med=np.median(c[m],0); lw=bl(c,45); o=c/np.maximum(lw,1)*(lw**.5*med**.5)*(SK*k/med); t[...,:3]=o; t[...,3]=np.minimum(t[...,3],60); print('skin',med.round()); return t.clip(0,255).astype(np.uint8)
def cloth_tex():
    """wristbands: red (his right, left half) and navy (left)"""
    rng=np.random.RandomState(1); H_,W_=128,512; n=nd.gaussian_filter(rng.randn(H_,W_),.8); n/=n.std(); v_=np.linspace(-1,1,H_)[:,None]; t=np.zeros((H_,W_,3))
    for a,b,c in(((0,256,(226,226,228)),(256,512,(226,226,228))) if V26 else ((0,256,(182,34,38)),(256,512,(37,38,60)))): t[:,a:b]=np.array(c,float)*(1+.05*n[:,a:b]-.22*abs(v_)**5)[...,None]
    return np.dstack([t,np.full((H_,W_),10.)]).clip(0,255).astype(np.uint8)
def strands(H_,W_,seed,s=(7,.9)): r_=np.random.RandomState(seed); n=nd.gaussian_filter(r_.randn(H_,W_),s,mode='wrap')+.6*nd.gaussian_filter(r_.randn(H_,W_),(s[0]*2,s[1]*2.2),mode='wrap')*2; return n/n.std()
# ---- face: the picture itself on the front, its tone carried round to the sides, painted short hair
PXC=945.5; EPY=141.5
def picx(x): s_=np.sign(x); a=abs(x); return PXC+s_*np.interp(a,[0,3.0,5.2,7.2,9],[0,21.5,39.5,56,70])
def picy(y): return np.interp(-y,[-184,-178,-171.95,-170.75,-166.45,-164.3,-163.1,-159.15,-156],[37,84,132,141.5,175,191.5,198.5,232,257])
def face_tex():
    W_,H_=1024,512; e=TB[VS['tex']]; src=dec(e).astype(np.float32); T=cv2.resize(src,(W_,H_),interpolation=cv2.INTER_CUBIC).clip(0,255); al=T[...,3]; T=T[...,:3]; pos,nr,cov=raster(VS,W_,H_,Pv); org,_,_=raster(VS,W_,H_); x,y,z=np.moveaxis(pos,2,0); a=np.arctan2(x,2.2-z); l=lum(T)
    nr=np.stack([bl(nr[...,k],2) for k in range(3)],-1); earT=(np.arange(W_)[None]<W_*.085)&(np.arange(H_)[:,None]<H_*.30)&cov
    # picture: eyes painted over with skin, enlarged
    X0,Y0,X1,Y1=860,30,1032,262; A=rgb[Y0:Y1,X0:X1].copy(); gy,gx=np.mgrid[Y0:Y1,X0:X1]; eyeM=np.zeros(gx.shape,bool)
    for ex in(924,967): eyeM|=((gx-ex)/11.5)**2+((gy-141)/5.4)**2<1
    A=cv2.inpaint(A.clip(0,255).astype(np.uint8),eyeM.astype(np.uint8)*255,5,cv2.INPAINT_TELEA).astype(np.float32)
    # skin area of the picture: inside the outline, no hair, no ears; spread outwards row by row
    hw=np.interp(gy,[95,108,122,140,160,180,195,205,215,225,232],[36,40,43,44,43,39,36,33,27,17,6]); ok=(abs(gx-PXC)<hw)&(gy>99)&(gy<231); A=np.where(ok[...,None],A,fillout(A,ok)); far=bl(A,7); w_=bl(ok.astype(np.float32),2.5)[...,None]; w_=np.clip(w_*2-1,0,1); A=A*w_+far*(1-w_)
    lo=bl(A,24); tone=SK/np.median(lo[ok],0); A=A*(np.median(lum(lo)[ok])/np.maximum(lum(lo),20))[...,None]**.42*(tone/tone.mean())**.5*1.09
    k=5; A4=cv2.resize(A,None,fx=k,fy=k,interpolation=cv2.INTER_CUBIC); A4=np.clip(A4+.55*(A4-bl(A4,5)),0,255); px,py=picx(x),picy(y); R=samp(A4,(px-X0)*k+k/2-.5,(py-Y0)*k+k/2-.5)
    front=(x**2>=0)&(z<5)&(nr[...,2]<.35)&~earT
    # native detail: pores, lids, lips crease
    d=np.clip(l/np.maximum(bl(l,5),1),.75,1.25); lid=np.exp(-(((abs(x)-3.0)/2.0)**2+((y-EYE)/.62)**2)**2); lc=T/np.maximum(np.median(T[(lid>.7)&cov],0),1); lidc=SK*.86*np.clip(lc,.35,1.25); X=R*(1+.45*(d-1))[...,None]; X=X*(1-lid[...,None]*.85)+lidc*lid[...,None]*.85
    line=np.exp(-((y-(EYE+.62-.10*(abs(x)-3)**2))/.13)**2)*sm((1.75-abs(abs(x)-3.0))/.4)*(z<-2); X*=(1-.45*line)[...,None]
    # sides, neck, ears: skin tone with the game's own detail
    dk=sm((105-bl(l,3))/25); d=d*(1-dk)+dk; N_=SK*np.clip(d,.85,1.15)[...,None]; ws=sm((1.12-abs(a))/.5)*front; ws=bl(ws,2)[...,None]; side=samp(bl(A,7),PXC+np.sign(x)*33-X0,py-Y0)*np.array([1.0,1.0,1.0]); side=side*(1+.6*(d-1))[...,None]; ns=sm((abs(a)-1.7)/.5)[...,None]; side=side*(1-ns)+N_*.95*ns
    X=X*ws+side*(1-ws); aa=np.degrees(abs(a)); jaw=np.interp(aa,[0,25,45,65,85,100],[158.9,159.6,160.9,162.6,165.0,166.5]); stub=.17*sm((np.interp(aa,[30,60,90],[164,166.5,170])-y)/2.5)*sm((aa-30)/20)*sm((100-aa)/12); X*=(1-stub)[...,None]; neck=bl(np.maximum(sm((jaw-y)/1.3),sm((-nr[...,1]-.45)/.3)*(y<jaw+1.5)*(z>-7.5)),2)[...,None]; nk=N_*np.array([.90,.88,.87]); nk=nk*(1-.16*sm((y-157.)/2.5)*sm((7-z)/9))[...,None]; X=X*(1-neck)+nk*neck
    e_=T/np.maximum(np.median(T[earT&cov],0),1); X=np.where(earT[...,None],SK*.97*np.clip(e_,.4,1.25),X)
    r_,c_=np.mgrid[:H_,:W_]; isl=(c_<W_*.085)&(r_<H_*.47); T_=T/np.maximum(np.median(T[isl&(l>70)],0),1); X=np.where((isl&~earT)[...,None],SK*.95*np.clip(T_,.15,1.25),X)
    # hair: dark short hair fading into the skin at the edges
    n=strands(H_,W_,3,(5,.8)); soft=np.interp(aa,[0,50,75,95,130,180],[.35,.5,.7,.8,1.3,1.8]); hm_=sm((y-hairline(a)+.35*soft*n*.5)/soft+.5); hm_=np.where(isl|(abs(x)>7.15)&(y<np.where(c_>W_*.5,171.3,172.9))&(z>-1.8)&(z<8.8),0,hm_); hm_=np.where(y<162,0,hm_); H=HAIR*(1+.20*n)[...,None].clip(.5,1.9); scalp=np.interp(aa,[0,90,140,180],[1.,.97,.93,.9]); hm_=hm_*scalp; X=X*(1-hm_[...,None])+H*hm_[...,None]
    al=np.minimum(al,42)*(1-hm_)+8*hm_; print('face',np.median(X[(ws[...,0]>.9)&cov],0).round(),'neck',np.median(X[(neck[...,0]>.9)&cov],0).round()); return np.dstack([X,al]).clip(0,255).astype(np.uint8)
def hair_uv(P): r,a=polar(P,C); th=np.arctan2(np.hypot(P[:,0],P[:,2]-3),P[:,1]-168.); return a,th
def hair_tex():
    H_,W_=512,512; n=strands(H_,W_,5,(1.0,9)); m=strands(H_,W_,8,(3,30)); return np.dstack([(HAIR*1.05)*(1+.20*n+.14*m)[...,None].clip(.45,2.4),np.full((H_,W_),9.)]).clip(0,255).astype(np.uint8)
def wrist(s_):
    q='_G_' if s_>0 else '_D_'; A_=[o for o in L0 if ('BRS' in o['name'] or 'MIN' in o['name']) and q in o['name']]; Pa=np.concatenate([o['P'] for o in A_]); Ia=sum([o['I'] for o in A_],[]); P=[];U=[];F=[];n=24; st=[(59.8,-.25),(59.9,.60),(60.8,.68),(64.4,.62),(68,.60),(69.2,.52),(69.9,.32),(70.0,-.3)]
    for t,h in st:
        c=Pa[abs(abs(Pa[:,0])-np.clip(t,60,69.5))<1.6][:,1:]; mid=(c.min(0)+c.max(0))/2; ra=(c.max(0)-c.min(0))/2
        for k in range(n+1): a=2*np.pi*k/n; P.append([s_*t,mid[0]+(ra[0]+h)*np.cos(a),mid[1]-(ra[1]+h)*np.sin(a)]); U.append([(.01 if s_<0 else .51)+.48*k/n,.04+.92*(t-59.8)/10.2])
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
    mine=[mk('pelo',Pc[first],Nc[first],Uc[first],ix.reshape(-1,3),[[('B_tête',1.)]]*len(first),HP)]+[mk('muneq_'+q,*wrist(s_),HC) for s_,q in((-1,'D'),(1,'G'))]
    skin=pick('BRS_D')['tex']; rep={VS['tex']:H('/face'),SH['tex']:H('/shirt'),SO['tex']:H('/short'),skin:H('/skin'),pick('CHS')['tex']:H('/shoe'),pick('CHT')['tex']:H('/sock')}
    texs={H('/face'):face_tex(),H('/shirt'):shirt_tex(),H('/short'):shorts_tex(),H('/skin'):skin_tex(skin),H('/shoe'):shoe_tex(),H('/sock'):sock_tex(),HC:cloth_tex(),HP:hair_tex()}
    for h,t in texs.items(): nm=next(n for n in('face','shirt','short','skin','shoe','sock','cloth','pelo') if H('/'+n)==h); Image.fromarray(t).save(OUT+'/%s.png'%nm); Image.fromarray(t[...,:3]).save(OUT+'/rgb_%s.png'%nm)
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
