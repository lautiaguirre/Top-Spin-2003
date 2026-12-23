import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from play import *
ids=[int(x) for x in sys.argv[3].split(',')]; off=[-24,-12,-6,0,6,12,20,30,44]
import shots
out=[]
for i in ids:
    a=A[idm[i]]; G,P=fk(a,par); c=[e for e in shots.events(a) if e[4]][0][2]
    fr=[min(max((c+o)//2,0),a.nf-1) for o in off]; out.append(strip(G,P,fr,yaw=float(sys.argv[4]) if len(sys.argv)>4 else 0,H=210,W_=190,h=250))
Image.fromarray(np.concatenate(out,0)).save(S+'/'+sys.argv[2])
