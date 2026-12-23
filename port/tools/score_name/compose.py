import sys; sys.path.insert(0,'.')
from glyphs import *
from PIL import Image
U={}
def runs(n):
    if n not in U: U[n]=unshear(load(n))
    u=U[n]; pu=u.load(); W=u.size[0]
    c=[any(white(pu[x,y]) for y in range(4,12)) for x in range(W)]
    r=[];x=0
    while x<W:
        if c[x]:
            s=x
            while x<W and c[x]: x+=1
            r.append((s,x))
        else: x+=1
    return r
for n in ['Gambill','Baretto','HewittX','Sampras','Robredo','TukurXX']: print(n, runs(n))

def glyph(n,ws,we):
    runs(n); u=U[n]; pu=u.load()
    g=Image.new('RGBA',(we+3-ws,16),(0,0,0,0)); pg=g.load()
    for x in range(ws,we+3):
        for y in range(16):
            p=pu[x,y]
            if x>=we and white(p): continue
            pg[x-ws,y]=p
    return g,we-ws
G={'J':('Gambill',25,33),'M':('Gambill',34,46),'.':('Gambill',49,52),'D':('Baretto',40,51),'E':('Baretto',52,61),
   'L':('HewittX',39,49),'P':('Sampras',32,41),'O':('Robredo',119,129),'T':('TukurXX',45,54),'RO':('Robredo',52,73)}
seq=['J',1,'M',3,'.',6,'D',1,'E',1,'L',6,'P',1,'O',1,'T',1,'RO']
gl={k:glyph(*v) for k,v in G.items()}
total=sum(s if isinstance(s,int) else gl[s][1] for s in seq)
x=130-total; print('start',x,'total',total)
u=Image.new('RGBA',(140,16),(0,0,0,0))
for s in seq:
    if isinstance(s,int): x+=s; continue
    img,w=gl[s]; u.alpha_composite(img,(x,0)); x+=w
out=reshear(u).crop((0,0,128,16))
out.save('DelPotro.png')
bg=Image.new('RGBA',(512,192),(60,60,90,255))
bg.alpha_composite(out.resize((512,64),Image.NEAREST),(0,0)); bg.alpha_composite(load('Gambill').resize((512,64),Image.NEAREST),(0,64)); bg.alpha_composite(load('Baretto').resize((512,64),Image.NEAREST),(0,128)); bg.save('compare.png')
