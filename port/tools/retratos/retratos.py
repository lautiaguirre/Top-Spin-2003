# PLAYER SELECT pictures (big Vignette1 256x256, small VignetteVisage 64x64) of Nadal, Djoko Prime, Djoko 2026 and Del Potro, made from their game models.
#   python port\tools\retratos\retratos.py <work folder> [nadal prime 2026 delpo] [-draft]     (from the project folder)
#   -> port\tools\nadal\assets, port\tools\djokovic\assets, assets2026: Vignette1.png, VignetteVisage.png; instalar.py puts them in the game.
import os, sys
HERE=os.path.dirname(os.path.abspath(__file__)); T=os.path.dirname(HERE); W=sys.argv[1]; ARG=sys.argv[2:]; os.makedirs(W,exist_ok=True)
sys.path[:0]=[HERE,os.path.join(T,'federer')]
from pak import Pak
if not os.path.exists(W+'/Men.fig'):
    with open('game/Media/Wads/GamePart.wad','rb') as f: Q=Pak(f,0); open(W+'/Men.fig','wb').write(Q.data(Q.find('Men.fig')[1]))
sys.argv=['base',W]; sys.path.insert(0,os.path.join(T,'djokovic','src'))
import base as b, numpy as np, importlib.util
from PIL import Image
from render import render
sp=importlib.util.spec_from_file_location('retpose',HERE+'/pose.py'); po=importlib.util.module_from_spec(sp); sp.loader.exec_module(po)
WHO={'nadal':os.path.join(T,'nadal','assets'),'prime':os.path.join(T,'djokovic','assets'),'2026':os.path.join(T,'djokovic','assets2026'),'delpo':os.path.join(T,'delpotro','assets')}
def load(d):
    L,te=b.objs(d+'/PlayerLod00.ooo',d+'/Tex.pak'); K=[]; seen=set()
    for o in L:
        n=o['name'].lower(); k=(o['name'],round(o['P'][:,0].mean(),1),len(o['P']))
        if o['tex'] is None or 'cil' in n or ('oeil' in n and k in seen) or not len(o['F']): continue      # the gloss of the eyes repeats the eye
        seen.add(k); q=0; o['spec']=.10 if any(x in n for x in('vsg','brs','min','epl')) else .03 if 'oeil' in n else .2 if 'raquette' in n else .015; parts={}
        for t in b.preview.triangles(o['o']): h=t[4] if t[4] in te else o['tex']; parts.setdefault(h,[]).append(o['F'][q:q+len(t[3])]); q+=len(t[3])
        for h,f in parts.items(): K.append(dict(o,r='raquette' in n,F=np.concatenate(f),tex=b.dec(te[h]),cut='raquette' in n and sum(map(len,f))<9))      # cut: the strings
    return K
def shoulder(q):
    """racket resting on the shoulder, the other arm down"""
    g=-1 if q=='D' else 1; r='G' if q=='D' else 'D'; p=po.Pose(b.fig); ax=(-g*.27,.50,.82)
    p.arm_(r,(-g*.17,-1,.12),(-g*.05,-1,-.2),(-g*.02,-1,-.18),(g*.25,-.1,-1),curl=28,claw=12,cl=-8)
    p.arm_(q,(g*.24,-.92,-.24),(-g*.10,.80,-.56),(-g*.75,.45,-.45),ax,curl=68,claw=38,cl=-5)
    return p.racket(q,ax)
def crossed():
    """arms crossed: the right hand goes under the left arm, the left one lies on the right arm"""
    p=po.Pose(b.fig)
    p.arm_('D',(-.10,-.90,-.42),(.90,.10,-.42),(.96,.03,.30),(.05,.95,.2),curl=26,claw=62,cl=-9)
    p.arm_('G',(.08,-.80,-.62),(-.92,.02,-.38),(-.95,.12,.32),(.15,.95,.1),curl=16,claw=20,cl=-9)
    return p
def upright():
    """Del Potro: the racket upright beside the head, as he waits for the forehand; the other arm down"""
    p=po.Pose(b.fig); ax=(-.10,.985,-.08)
    p.arm_('G',(.17,-1,.12),(.05,-1,-.2),(.02,-1,-.18),(-.25,-.1,-1),curl=28,claw=12,cl=-8)
    p.arm_('D',(-.30,-.93,.05),(-.18,.30,-.93),(-.05,.25,-.96),ax,curl=68,claw=38,cl=-5)
    return p.racket('D',ax)
def build(w):
    if w=='delpo': return upright().turn(-14,2,2).lean(0,18)
    if w=='nadal': return shoulder('G').turn(12,3,3).lean(0,-26)
    if w=='prime': return shoulder('D').turn(-12,3,-3).lean(0,26)
    return crossed().turn(12,3,2).lean(0,-24)
if __name__=='__main__':
    dr='-draft' in ARG; who=[a for a in ARG if a in WHO] or list(WHO); sh=Image.new('RGBA',(len(who)*520,700),(60,80,150,255))
    for i,w in enumerate(who):
        p=build(w); O=[p.apply(o) for o in load(WHO[w]) if w!='2026' or 'raquette' not in o['name'].lower()]; hv=np.concatenate([o['P'] for o in O if any(k in o['name'].lower() for k in('vsg','pelo','vincha'))]); hv=hv[hv[:,1]>158]; c=(hv.min(0)+hv.max(0))/2; kw=dict(ss=2,ndir=16) if dr else dict(ss=4,ndir=90)
        a=Image.fromarray(render(O,256,(c[0]*.35,141.8),90,**kw))
        s=Image.fromarray(render([o for o in O if not o['r']],64,(c[0],c[1]-.8),26,**dict(kw,ss=kw['ss']*2)))
        out=W if dr else WHO[w]; a.save(out+('/%s_'%w if dr else '/')+'Vignette1.png'); s.save(out+('/%s_'%w if dr else '/')+'VignetteVisage.png')
        z=a.resize((512,512),Image.LANCZOS); sh.alpha_composite(z,(i*520,0)); z=s.resize((180,180),Image.LANCZOS); sh.alpha_composite(z,(i*520+20,516)); sh.alpha_composite(s,(i*520+250,570))
    sh.convert('RGB').save(W+'/hoja.png')
