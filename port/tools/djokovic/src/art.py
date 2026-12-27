# Portraits (PLAYER SELECT) and scoreboard name of Djokovic:  art.py <S> [2026]   -> S\out (S\out26)\Vignette1.png, VignetteVisage.png, ScoreName.dds
from base import *
sys.path.append(os.path.join(HERE,'..','..','score_name'))
import glyphs as gm, dxt3
from scipy.spatial.transform import Rotation as Ro
def portrait():
    L,te=objs(OUT+'/PlayerLod00.ooo',OUT+'/Tex.pak'); L=[o for o in L if not any(k in o['name'].lower() for k in('raquette','cil'))]; seen=set(); K=[]
    for o in L:                                   # the eyes come twice: the picture first, the gloss after it is skipped
        k=(o['name'],round(o['P'][:,0].mean(),1),len(o['P']))
        if 'oeil' in o['name'] and k in seen: continue
        seen.add(k); K.append(o)
    M={}
    for s,q in((-1,'D'),(1,'G')):
        R=Ro.from_euler('zyx',[-s*68,s*-12,0],degrees=True).as_matrix(); p=np.array(fig['B_bras_'+q]); t=p-R@p; e=np.array(fig['B_avant_bras_'+q]); R2=R@Ro.from_euler('y',s*-48,degrees=True).as_matrix(); t2=(R@e+t)-R2@e
        for b in fig:
            if b.strip().endswith('_'+q) or('_%s_'%q in b and 'main' in b):
                if 'main' in b or 'poignet' in b or 'avant' in b: M[b]=(R2,t2)
                elif b=='B_bras_'+q: M[b]=(R,t)
    for o in K:
        P=np.zeros_like(o['P']); N=np.zeros_like(o['P'])
        for k,(p,n,i) in enumerate(zip(o['P'],o['N'],o['I'])):
            for b,w in i: m=M.get(b); P[k]+=w*(p if m is None else m[0]@p+m[1]); N[k]+=w*(n if m is None else m[0]@n)
        o['P'],o['N']=P,N
    W=[dict(o,tex=1) for o in K]; white={1:dict(data=None)}
    def shot(n,h,c,yaw,ss):
        a=show(K,te,yaw,n,n,c,h,ss=ss,bg=0).astype(float); V=np.concatenate([o['P'] for o in K]); off=np.cumsum([0]+[len(o['P']) for o in K]); F=np.concatenate([o['F']+q for o,q in zip(K,off)])
        k=view(V.astype(np.float32),F,yaw,n,n,c=c,h=h,vcol=np.full((len(V),3),4000.),front=-1,ss=ss,bg=0)[...,0].astype(float); return Image.fromarray(np.dstack([np.clip(a/np.maximum(k[...,None]/255,.05)*1.06,0,255),k]).astype(np.uint8))
    shot(256,88,(0,143,0),.30,4).save(OUT+'/Vignette1.png'); shot(64,31,(0,170.3,-2),.30,8).save(OUT+'/VignetteVisage.png')
DIGITS={'0':('.########.','###....###','###....###','###....###','###....###','###....###','###....###','.########.'),
'2':('#########.','.......###','.......###','.########.','###.......','###.......','###.......','##########'),
'6':('.#########','###.......','###.......','#########.','###....###','###....###','###....###','.########.')}
def digit(k):
    """white strokes with the black shadow (right, down) of the game's letters"""
    g=Image.new('RGBA',(13,16)); p=g.load()
    for dx,dy,a in((2,1,120),(1,1,230),(1,0,200),(0,0,None)):
        for y,r in enumerate(DIGITS[k]):
            for x,c in enumerate(r):
                if c=='#': p[x+dx,y+4+dy]=(0,0,0,max(a,p[x+dx,y+4+dy][3])) if a else ((239,239,239,255) if y<7 else (222,222,222,255))
    return g,10
def score():
    """DJOKO PRIME / DJOKO 2026 with letters of other players' names; the digits (the game has none) are drawn here"""
    files=S+'/sn/'; os.makedirs(files,exist_ok=True)
    def load(n):
        f=files+n+'.dds'
        if not os.path.exists(f):
            with open('game/Media/Wads/Players/%s00.wad'%n,'rb') as fh: Q=Pak(fh,0); open(f,'wb').write(Q.data(Q.find('ScoreName.dds')[1]))
        return Image.open(f).convert('RGBA')
    U={}
    def glyph(n,ws,we,drop=lambda x,y:False):
        if n not in U: U[n]=gm.unshear(load(n))
        pu=U[n].load(); g=Image.new('RGBA',(we+3-ws,16)); pg=g.load()
        for x in range(ws,we+3):
            for y in range(16):
                p=pu[x,y]
                if x>=we and gm.white(p) or drop(x-ws,y): continue
                pg[x-ws,y]=p
        return g,we-ws
    G={'P':('Sampras',32,41),'R':('Robredo',52,62),'M':('HingisX',39,52),'E':('Baretto',52,61),'D':('Baretto',40,51),'J':('BlakeXX',47,55),'O':('KoenigX',72,84),'K':('KoenigX',60,71),'I':('KoenigX',109,117,lambda x,y:y>=7 and x<2)}
    gl={k:glyph(*q) for k,q in G.items()}; gl.update({k:digit(k) for k in '026'}); Q=[z for c in('DJOKO 2026' if V26 else 'DJOKO PRIME') for z in((5,) if c==' ' else (c,2 if c.isdigit() else 1))][:-1]; x=130-sum(s if isinstance(s,int) else gl[s][1] for s in Q); u=Image.new('RGBA',(140,16)); print('start',x)
    for s in Q:
        if isinstance(s,int): x+=s; continue
        u.alpha_composite(gl[s][0],(x,0)); x+=gl[s][1]
    o=gm.reshear(u).crop((0,0,128,16)); o.save(OUT+'/ScoreName.png'); load('Robredo'); open(OUT+'/ScoreName.dds','wb').write(dxt3.encode(o,open(files+'Robredo.dds','rb').read()[:128]))
if __name__=='__main__':
    score(); portrait(); c=Image.new('RGBA',(1100,520),(110,110,150,255))
    for f_,xy,z in(('Vignette1',(0,0),2),('VignetteVisage',(530,10),4),('ScoreName',(530,320),4)): a=Image.open(OUT+'/%s.png'%f_); c.alpha_composite(a.resize((a.size[0]*z,a.size[1]*z),0),xy)
    c.convert('RGB').save(S+('/art26.png' if V26 else '/art.png'))
