import sys,re
S=sys.argv[1]; L=open(S+'/game.asm',errors='replace').read().split('\n'); pos={}
for i,l in enumerate(L):
    m=re.match(r'\s*([0-9A-F]{8}):',l)
    if m: pos[int(m[1],16)]=i
for r in sys.argv[2:]:
    a,b=[int(x,16) for x in r.split('-')]; print('---',r)
    for k in range(a,b):
        if k in pos:
            t=re.sub(r'\s+',' ',L[pos[k]].strip().replace('dword ptr ','').replace('byte ptr ','b:'))[:66]
            if ' int 3' not in t: print(t[3:])
