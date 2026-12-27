# drawings of S\out beside the picture:  look.py <S> [2026]  -> S\full.png, S\head.png
from base import *
L,te=objs(OUT+'/PlayerLod00.ooo',OUT+'/Tex.pak'); L=[o for o in L if 'CIL' not in o['name'] and 'raquette' not in o['name'].lower()]
part=next((a for a in sys.argv[2:] if a!='2026'),'all')
P=Image.open('Djoko/Djoko imagen.png').convert('RGB')
if part!='head': im=[show(L,te,a,1000,W_,(0,92,0),190) for a,W_ in((0,1000),(np.pi,1000),(np.pi/2,420))]; q=np.asarray(P.crop((690,20,1210,1500)).resize((351,1000),Image.LANCZOS)); Image.fromarray(np.concatenate([q]+im,1)).save(S+'/full.png')
if part!='full': im=[show(L,te,a,560,480,(0,169.5,0),31) for a in(0,.6,1.57,2.4,np.pi)]; q=np.asarray(P.crop((842,28,1049,270)).resize((480,560),Image.LANCZOS)); r=np.concatenate([q]+im[:2],1),np.concatenate(im[2:],1); Image.fromarray(np.concatenate(r,0)).save(S+'/head.png')
