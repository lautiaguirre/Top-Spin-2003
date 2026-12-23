import sys,glob
import numpy as np
from PIL import Image,ImageDraw
from concurrent.futures import ThreadPoolExecutor
R,S=sys.argv[1:3]; cols=9; fs=sorted(glob.glob(R+'/*Game1*.bmp')); print(len(fs)); fs=fs[10:]; fs=fs[::max(1,len(fs)//99)]; W,H=1900//cols,1900*3//cols//4
def one(f):
    a=Image.open(f).convert('RGB'); x=np.asarray(a)[::2,::2].astype(int); m=(x[...,1]>x[...,0]+35)&(x[...,1]>x[...,2]+45); m[:90]=0; ys,xs=np.nonzero(m)
    if len(xs)<25: return None
    else:
        cx,cy=int(np.median(xs))*2,int(np.median(ys))*2; h=max(30,np.percentile(ys,95)-np.percentile(ys,5))*2; w=int(h*3.0); hh=int(w*.75); c=a.crop((cx-w//2,cy-hh//2,cx+w//2,cy+hh//2)).resize((W,H))
    ImageDraw.Draw(c).text((3,3),f[-9:-4],fill=(255,255,0)); return c
with ThreadPoolExecutor(6) as ex: cs=[c for c in ex.map(one,fs) if c]
im=Image.new('RGB',(cols*W,-(-len(cs)//cols)*H))
for k,c in enumerate(cs): im.paste(c,(k%cols*W,k//cols*H))
im.save(S+'/z.png')
