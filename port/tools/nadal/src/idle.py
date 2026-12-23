import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from play import *
out=[]
for i in [int(x) for x in sys.argv[3].split(',')]:
    a=A[idm[i]]; G,P=fk(a,par); fr=np.linspace(0,a.nf-1,4).astype(int)
    r=[strip(G,P,fr,yaw=y,H=260,W_=170,h=200,c=(0,95,0)) for y in(0,1.57,3.14)]
    out.append(np.concatenate(r,1))
Image.fromarray(np.concatenate(out,0)).save(S+'/'+sys.argv[2])
