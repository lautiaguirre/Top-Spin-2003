# drawings of S\out beside the picture:  look.py <S> [full|head]  -> S\full.png, S\head.png
import os,sys; sys.path.insert(1,os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','..','djokovic','src'))
from base import *
L,te=objs(OUT+'/PlayerLod00.ooo',OUT+'/Tex.pak'); L=[o for o in L if 'CIL' not in o['name'] and 'raquette' not in o['name'].lower()]
part=next(iter(sys.argv[2:]),'all'); P=Image.open('Delpo/Delpo 3D.webp').convert('RGB')
if part!='head': im=[show(L,te,a,1000,W_,(0,92,0),190) for a,W_ in((0,900),(np.pi,900),(np.pi/2,420))]; q=[np.asarray(P.crop((x,8,x+258,752)).resize((347,1000),Image.LANCZOS)) for x in(345,731)]; Image.fromarray(np.concatenate(q+im,1)).save(S+'/full.png')
if part!='full': im=[show(L,te,a,560,480,(0,169.5,0),34) for a in(0,.6,1.57,2.4,np.pi)]; q=np.asarray(P.crop((416,8,530,141)).resize((480,560),Image.LANCZOS)); q2=np.asarray(P.crop((803,8,917,141)).resize((480,560),Image.LANCZOS)); r=np.concatenate([q]+im[:3],1),np.concatenate([q2,im[4],im[3],im[1]],1); Image.fromarray(np.concatenate(r,0)).save(S+'/head.png')
