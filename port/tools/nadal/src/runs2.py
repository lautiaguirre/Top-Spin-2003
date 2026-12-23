import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from play import *; import runmod,lasso
out=[]
for i in [int(x) for x in sys.argv[3].split(',')]:
    a=A[idm[i]]; R,T=runmod.run(a,par); G,P=lasso.fkall(R,T,par); G0,P0=fk(a,par); print(i,'foot shift',abs(P[:,[18,23]]-P0[:,[18,23]]).max().round(1),'loop gap',np.linalg.norm(P[0]-P[-1],axis=1).max().round(1),np.linalg.norm(P0[0]-P0[-1],axis=1).max().round(1)); fr=np.linspace(0,a.nf-1,8).astype(int)
    out.append(np.concatenate([strip(G,P,fr,yaw=y,H=170,W_=115,h=200,c=(0,90,0)) for y in(0,1.57)],1))
Image.fromarray(np.concatenate(out,0)).save(S+'/'+sys.argv[2])
