from check import *
import glyphs as gm, dxt3
from scipy.spatial.transform import Rotation as Ro
def portrait():
    V,n,U,F_,I,big=loadm(S+'/out/PlayerLod00.ooo',S+'/out/Tex.pak')
    rk=np.array([i[0][0]=='B_raquette_01' for i in I]); F_=F_[~rk[F_].any(1)]
    M={}
    for s,q in((-1,'D'),(1,'G')):
        R=Ro.from_euler('zyx',[-s*66,s*-14,0],degrees=True).as_matrix(); p=np.array(fig['B_bras_'+q]); t=p-R@p
        e=np.array(fig['B_avant_bras_'+q]); R2=R@Ro.from_euler('y',s*-62,degrees=True).as_matrix(); t2=(R@e+t)-R2@e
        for b in fig:
            if b.strip().endswith('_'+q) or ('_%s_'%q in b and 'main' in b):
                if 'main' in b or 'poignet' in b or 'avant' in b: M[b]=(R2,t2)
                elif b=='B_bras_'+q: M[b]=(R,t)
    P=bend(V,I,M); nn=vnormals(P,F_); 
    if np.mean((nn*(P-P.mean(0))).sum(1)>0)<.5: nn=-nn
    big=big.copy()
    def shot(W,h,c_,yaw,ss):
        kw=dict(c=c_,h=h,uv=U,tex=big,front=-1,ss=ss)
        a=view(P,F_,yaw,W,W,bg=0,**kw); k=view(P,F_,yaw,W,W,bg=0,c=c_,h=h,vcol=np.full((len(P),3),4000.),front=-1,ss=ss)[...,0]
        rgb=np.clip(a.astype(float)/np.maximum(k[...,None]/255,.05),0,255); return Image.fromarray(np.dstack([rgb,k]).astype(np.uint8))
    shot(256,88,(0,143,0),.32,4).save(S+'/out/Vignette1.png'); shot(64,33,(0,169.5,-3),.32,8).save(S+'/out/VignetteVisage.png')
def score():
    gm.load=lambda n:Image.open(S+'/sn/'+n+'.dds').convert('RGBA'); U={}
    def glyph(n,ws,we):
        if n not in U: U[n]=gm.unshear(gm.load(n))
        pu=U[n].load(); g=Image.new('RGBA',(we+3-ws,16)); pg=g.load()
        for x in range(ws,we+3):
            for y in range(16):
                p=pu[x,y]
                if x>=we and gm.white(p): continue
                pg[x-ws,y]=p
        return g,we-ws
    G={'R':('Robredo',52,62),'.':('Gambill',49,52),'N':('NashXXX',78,91),'A':('NashXXX',92,104),'D':('Baretto',40,51),'L':('HewittX',39,49)}
    SEQ=['R',3,'.',6,'N',1,'A',1,'D',1,'A',1,'L']; gl={k:glyph(*q) for k,q in G.items()}
    x=130-sum(s if isinstance(s,int) else gl[s][1] for s in SEQ); u=Image.new('RGBA',(140,16))
    for s in SEQ:
        if isinstance(s,int): x+=s; continue
        u.alpha_composite(gl[s][0],(x,0)); x+=gl[s][1]
    o=gm.reshear(u).crop((0,0,128,16)); o.save(S+'/out/ScoreName.png'); open(S+'/out/ScoreName.dds','wb').write(dxt3.encode(o,open(S+'/sn/TukurXX.dds','rb').read()[:128]))
if __name__=='__main__':
    score(); portrait(); c=Image.new('RGBA',(1100,520),(110,110,150,255))
    for f_,xy,z in(('Vignette1',(0,0),2),('VignetteVisage',(530,10),4),('ScoreName',(530,320),4)):
        a=Image.open(S+'/out/%s.png'%f_); c.alpha_composite(a.resize((a.size[0]*z,a.size[1]*z),0),xy)
    c.convert('RGB').save(S+'/art.png')
