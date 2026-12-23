import sys; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from orig import *
if __name__=='__main__':
    L,te=objs(S+'/out3/PlayerLod00.ooo',S+'/out3/Tex.pak')
    if sys.argv[2]=='face': im=np.concatenate([show(L,te,a,640,470,(0,169,0),31) for a in(0,.75,1.57,3.14)],1)
    else: im=np.concatenate([show(L,te,a,800,620 if a in(0,np.pi) else 330,(0,112,0),148) for a in(0,np.pi,1.57)],1)
    Image.fromarray(im).save(S+'/v3_%s.png'%sys.argv[2])
