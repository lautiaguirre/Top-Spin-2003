def triset(s):
    r=[]
    for k in range(len(s)-2):
        a,b,c=s[k:k+3]
        if a!=b and b!=c and a!=c: r.append((a,b,c) if k%2==0 else (b,a,c))
    return r
canon=lambda t:min((t[0],t[1],t[2]),(t[1],t[2],t[0]),(t[2],t[0],t[1]))
def stripify(tris):
    """Greedy strips over shared edges, joined with degenerate triangles only (even start = winding kept)."""
    edge={}
    for i,(a,b,c) in enumerate(tris):
        for x,y,z in((a,b,c),(b,c,a),(c,a,b)): edge.setdefault((x,y),[]).append((i,z))
    used=[False]*len(tris); out=[]
    def grow(i,rot,commit):
        t=tris[i]; s=list(t[rot:]+t[:rot]); us=[i]; loc={i}
        while True:
            k=len(s)-2; e=(s[-2],s[-1]) if k%2==0 else (s[-1],s[-2])
            n=next(((j,z) for j,z in edge.get(e,()) if not used[j] and j not in loc),None)
            if n is None: return s,us
            s.append(n[1]); us.append(n[0]); loc.add(n[0])
    for i in range(len(tris)):
        if used[i]: continue
        s,us=max((grow(i,r,0) for r in range(3)),key=lambda q:len(q[1]))
        for j in us: used[j]=True
        if out:
            out.append(out[-1])
            if len(out)%2==0: out.append(out[-1])
            out.append(s[0])
        out+=s
    assert sorted(map(canon,triset(out)))==sorted(map(canon,tris)),'strip does not reproduce the triangles'
    return out
