import struct,sys,io
from PIL import Image
def c565(r,g,b): return ((r*31+127)//255)<<11 | ((g*63+127)//255)<<5 | ((b*31+127)//255)
def rgb(c): return (((c>>11)&31)*255//31, ((c>>5)&63)*255//63, (c&31)*255//31)
def block(px):  # 16 RGBA
    a=0
    for i,p in enumerate(px): a|=((p[3]*15+127)//255)<<(4*i)
    cols=[p[:3] for p in px if p[3]>0] or [(0,0,0)]
    lum=lambda c: c[0]*299+c[1]*587+c[2]*114
    hi=max(cols,key=lum); lo=min(cols,key=lum)
    c0,c1=c565(*hi),c565(*lo)
    if c0<c1: c0,c1=c1,c0
    if c0==c1:
        idx=0; return struct.pack('<QHHI',a,c0,c1,0)
    p0,p1=rgb(c0),rgb(c1)
    pal=[p0,p1,tuple((2*a_+b_)//3 for a_,b_ in zip(p0,p1)),tuple((a_+2*b_)//3 for a_,b_ in zip(p0,p1))]
    bits=0
    for i,p in enumerate(px):
        k=min(range(4),key=lambda j: sum((p[t]-pal[j][t])**2 for t in range(3)))
        bits|=k<<(2*i)
    return struct.pack('<QHHI',a,c0,c1,bits)
def encode(img,header):
    w,h=img.size; px=img.load(); out=bytearray(header)
    for by in range(0,h,4):
        for bx in range(0,w,4):
            out+=block([px[bx+i%4,by+i//4] for i in range(16)])
    return bytes(out)
if __name__=='__main__':
    src,hdrsrc,dst=sys.argv[1:4]
    img=Image.open(src).convert('RGBA'); hdr=open(hdrsrc,'rb').read()[:128]
    data=encode(img,hdr); open(dst,'wb').write(data)
    back=Image.open(io.BytesIO(data)).convert('RGBA')
    err=sum(abs(a-b) for p,q in zip(img.getdata(),back.getdata()) for a,b in zip(p,q))/(128*16*4)
    print(len(data),'bytes, mean abs error',round(err,2))
