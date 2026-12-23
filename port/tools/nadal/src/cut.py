from rig import *
def loops(F_):
    e={}
    for a,b,c_ in F_:
        for x,y in((a,b),(b,c_),(c_,a)): e[(x,y)]=e.get((x,y),0)+1
    bd={}
    for (x,y) in e:
        if (y,x) not in e: bd.setdefault(y,[]).append(x)      # reversed: hole winding
    out=[]
    while bd:
        s=next(iter(bd)); L=[s]; cur=s
        while cur in bd:
            nx=bd[cur].pop(); 
            if not bd[cur]: del bd[cur]
            if nx==s: break
            if nx in L: 
                k=L.index(nx); out.append(L[k:]); L=L[:k]
            L.append(nx); cur=nx
        out.append(L)
    return [l for l in out if len(l)>2]
def stretch(P,Bp,F_):
    r=[]
    for i,j in((0,1),(1,2),(2,0)):
        r.append(np.linalg.norm(Bp[F_[:,i]]-Bp[F_[:,j]],axis=1)/np.maximum(np.linalg.norm(P[F_[:,i]]-P[F_[:,j]],axis=1),.25))
    return np.max(r,0)
def cut(P,Bp,W,arm,verbose=True):
    F_=f.copy(); st=stretch(P,Bp,F_); base=len(loops(F_))
    a=arm[F_]; mixed=(a!=0).any(1)&(a==0).any(1); low=v[F_][:,:,1].min(1)<.745
    kill=mixed&low&(st>1.5)|(st>4)
    if verbose: print('pre-existing loops',base,'killed',kill.sum(),'max stretch left',np.sort(st[~kill])[-12:].round(2))
    F_=F_[~kill]; P2,B2,W2=[P],[Bp],[W]; nF=[]; n0=len(P); L=loops(F_); sizes=[]
    parts=[]
    for l in L:
        k=(arm[l]!=0)
        if len(l)>8:
            for _ in range(3): k=(k.astype(int)+np.roll(k,1)+np.roll(k,-1)+np.roll(k,2)+np.roll(k,-2))>=3
        l=np.array(l); sw=np.where(k!=np.roll(k,1))[0]
        if len(sw)==2 and min(k.sum(),(~k).sum())>2:       # hole shared by arm and torso: close each side on its own
            l=np.roll(l,-sw[0]); m=sw[1]-sw[0]; A_,B_=l[:m],l[m:]
            parts+=[list(A_),list(B_)]; nF+=[[A_[0],A_[-1],B_[0]],[A_[0],B_[0],B_[-1]]]
        else: parts.append(l)
        if verbose and len(l)>4: print('loop',len(l),'switches',len(sw))
    for l in parts:
        l=np.array(l); sizes.append((len(l),v[l].mean(0).round(2).tolist()))
        if len(l)==3: nF.append(l); continue
        w=W[l].mean(0); o=np.argsort(-w)[4:]; w[o]=0; w/=w.sum()
        P2.append(P[l].mean(0)[None]); B2.append(Bp[l].mean(0)[None]); W2.append(w[None])
        for x,y in zip(l,np.roll(l,-1)): nF.append([x,y,n0])
        n0+=1
    if verbose: print('loops filled',sizes)
    return np.concatenate(P2),np.concatenate(B2),np.concatenate(W2),np.concatenate([F_,np.array(nF).reshape(-1,3)]).astype(int)
if __name__=='__main__':
    P,Bp,W,names,arm,T=rig(); P2,B2,W2,F2=cut(P,Bp,W,arm); cc=np.concatenate([c,np.tile(c[arm!=0].mean(0),(len(P2)-len(P),1))])
    ff=F2[:,::-1]
    t=[]
    for pp in(B2,pose(B2,W2,names,45),pose(B2,W2,names,78),pose(B2,W2,names,55,45),pose(B2,W2,names,20,70)):
        t.append(np.concatenate([view(pp,ff,a,500,520,c=(0,140,0),h=85,vcol=cc,front=-1) for a in(0,np.pi)],0))
    Image.fromarray(np.concatenate(t,1)).save(S+'/cut.png')
