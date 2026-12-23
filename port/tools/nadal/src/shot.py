import sys,glob
from PIL import Image,ImageDraw
from concurrent.futures import ThreadPoolExecutor
S=sys.argv[1]; R=sorted(glob.glob('port/tests/runs/*'))[-1]; fs=sorted(glob.glob(R+'/*/screenshot_Game*.bmp')); print(R,len(fs)); n=int(sys.argv[2]); fs=fs[::max(1,-(-len(fs)//n))]
W,H=266,200
def one(f): a=Image.open(f).convert('RGB').resize((W,H)); ImageDraw.Draw(a).text((3,3),f[-9:-4],fill=(255,255,0)); return a
with ThreadPoolExecutor(6) as ex: cs=list(ex.map(one,fs))
im=Image.new('RGB',(7*W,-(-len(cs)//7)*H))
for k,c in enumerate(cs): im.paste(c,(k%7*W,k//7*H))
im.save(S+'/s.png')
