# old face | current | picture, same scale and views
import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from orig import *
A,ta=objs(S+'/out_v2/PlayerLod00.ooo',S+'/out_v2/Tex.pak'); B,tb=objs(S+'/out3/PlayerLod00.ooo',S+'/out3/Tex.pak')
B=[o for o in B if 'CIL' not in o['name']]
for o in B:
    if 'oeil' in o['name']: o['tex']=max(o['o']['mesh']['tex'],key=lambda q:0)[0] if 0 else o['tex']
rows=[np.concatenate([show(L,t,a,480,360,(0,168+d,0),29) for a in(0,.55,.95,1.57)],1) for L,t,d in((A,ta,-1.2),(B,tb,0))]
r=Image.open('Rafa/Rafa imagen.webp').convert('RGB').crop((424,20,524,153)).resize((360,480),Image.LANCZOS); im=np.concatenate(rows,0); q=np.zeros((960,360,3),np.uint8); q[:480]=np.asarray(r); Image.fromarray(np.concatenate([im,q],1)).save(S+'/cmp3.png')
