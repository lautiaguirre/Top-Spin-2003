import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from play import *
# close views: frames (id,frame fraction) x yaws, arms/hand of the viewer hidden
def tri_ok(): 
    e=np.linalg.norm(V[Fc][:,0]-V[Fc][:,1],axis=1); return ~((abs(V[Fc][:,:,0]).max(1)>76))
Fo=Fc[tri_ok()]
def cl(G,P,yaw,joint=5,h=75,H=340,W_=300):
    v,n=skin(G,P); return view(v,Fo,yaw,H,W_,c=P[joint],h=h,uv=UV,tex=TX,N=n,front=-1,ss=2)[:,::-1]
if __name__=='__main__':
    rows=[]
    for i,q in((852,1.),(846,.0),(846,1.),(1050,1.),(169,.3)):
        a=A[idm[i]]; G,P=fk(a,par); f=int(q*(a.nf-1)); r=nr=P[f,8]-P[f,12]; y0=0
        rows.append(np.concatenate([cl(G[f],P[f],y) for y in(0,1.0,2.1,3.14,4.2,5.3)],1))
    Image.fromarray(np.concatenate(rows,0)).save(S+'/'+sys.argv[2])
    a=A[idm[1050]]; G,P=fk(a,par); f=a.nf-1
    Image.fromarray(np.concatenate([cl(G[f],P[f],y,joint=6,h=34,H=560,W_=460) for y in(1.6,2.4,3.14,3.9)],1)).save(S+'/face.png')
