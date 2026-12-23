import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from play import *; import shots,lasso
RD=np.array([0,0,1.]); HG=np.array([0,0,1.])
if __name__=='__main__':
    off=[-6,0,4,8,12,16,20,24,30,38,50]; out=[]
    for i in [int(x) for x in sys.argv[3].split(',')]:
        a=A[idm[i]]; c=[e for e in shots.events(a) if e[4]][0][2]
        R,T=lasso.lasso(a,par,c/60,RD,HG); G,P=lasso.fkall(R,T,par); fr=[min(max((c+o)//2,0),a.nf-1) for o in off]
        for y in [float(v) for v in sys.argv[4].split(',')]: out.append(strip(G,P,fr,yaw=y,H=230,W_=170,h=250,c=(0,105,0)))
    Image.fromarray(np.concatenate(out,0)).save(S+'/'+sys.argv[2])
