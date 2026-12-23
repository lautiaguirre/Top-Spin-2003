import sys,struct; S=sys.argv[1]; sys.path[:0]=[S+'/work']
from art_ import *
d=open(S+'/Player.art','rb').read(); names,par,A,pos=parse(d); ev=open(S+'/Player.evx','rb').read()
idm=[struct.unpack_from('<i',d,len(d)-4*1083+4*k)[0] for k in range(1083)]
T=[struct.unpack_from('<2I',ev,0x20+8*k) for k in range(2108)]
E=[struct.unpack_from('<4f',ev,0x20+8*2108+16*k) for k in range(2491)]
rows=[l.rstrip('\n').split('|') for l in open(S+'/adb.txt')]
def foot(a):
    o=a.qo+a.nf*156+a.h[19]*4; e=a.end or len(d)-4332; return struct.unpack_from('<%di'%((e-o)//4),d,o)
def events(a):
    w=foot(a); n=a.h[11]; r=[]
    for k in range(n): t,i,s,e=w[6+4*k:10+4*k]; r.append((t,i,s,e,E[T[i][0]] if T[i][1] else None))
    return r
if __name__=='__main__':
    for r in rows:
        if 'Shoot' in r[10] and 'Baseline' in r[11] and r[15]=='Forehand' and 'TopSpin' in r[13]:
            a=A[idm[int(r[3])]]; G,P=fk(a,par); ev_=[x for x in events(a) if x[4]]
            s=[]
            for t,i,st,en,e in ev_:
                f=min(st//2,a.nf-1); rk=P[f,25]; s.append('t%d id%d @%d (%.0f,%.0f,%.2f,%.2f) hand(%.0f,%.0f,%.0f)'%(t,i,st,*e,*P[f,10]))
            print(r[0],r[3],r[4],r[12],'nf',a.nf,'pow',r[8][1:5],'|',' | '.join(s),'| all',[(x[0],x[2]) for x in events(a)])
