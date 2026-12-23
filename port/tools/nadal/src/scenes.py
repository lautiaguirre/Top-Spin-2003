# head close-ups of Nadal (white band above green shirt) from the last run, with the picture beside
import sys,glob,numpy as np, scipy.ndimage as nd
from PIL import Image,ImageDraw
from concurrent.futures import ThreadPoolExecutor
S=sys.argv[1]; R=sorted(glob.glob('port/tests/runs/*'))[-1]; fs=[f for f in sorted(glob.glob(R+'/*/screenshot_Game*.bmp')) if int(f[-9:-4])>535]
def g(f):
    try: a=Image.open(f).convert('RGB')
    except OSError: return None
    b=np.asarray(a.resize((320,240))).astype(int); m=(b[...,1]>b[...,0]*1.3)&(b[...,1]>b[...,2]*1.5)&(b[...,1]>55); m=nd.binary_opening(m,iterations=2); l,n=nd.label(m)
    if not n: return None
    s=nd.sum(m,l,range(1,n+1)); k=int(np.argmax(s)); o=nd.find_objects(l)[k]; w=np.where((l==k+1).sum(1)>0)[0]; top=w[0]*4; cx=int(np.median(np.where(l[w[0]:w[0]+12]==k+1)[1]))*4; sc=np.sqrt(s[k])*4
    return (f,s[k],cx,top,sc) if s[k]>450 and top>60 else None
with ThreadPoolExecutor(6) as ex: k=[x for x in ex.map(g,fs) if x]
print(R,len(k)); k=k[::max(1,-(-len(k)//11))]; im=Image.new('RGB',(1800,1350))
for i,(f,n,cx,top,sc) in enumerate(k[:11]): w=max(75,int(sc*.62)); a=Image.open(f).convert('RGB').crop((cx-w,top-int(w*1.35),cx+w,top+int(w*.65))).resize((450,450),Image.LANCZOS); ImageDraw.Draw(a).text((4,4),f[-9:-4],fill=(255,0,0)); im.paste(a,(i%4*450,i//4*450))
im.paste(Image.open('Rafa/Rafa imagen.webp').convert('RGB').crop((424,20,524,120)).resize((450,450),Image.LANCZOS),(1350,900)); im.save(S+'/s.png')
