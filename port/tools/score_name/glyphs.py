from PIL import Image
import sys,os
SL=0.55
def shift(y): return int(round((13-y)*SL))
def load(n):
    im=Image.open(os.path.join(os.path.dirname(__file__),n+'.dds')).convert('RGBA'); return im
def unshear(im):
    w,h=im.size; out=Image.new('RGBA',(w+12,h),(0,0,0,0)); px=im.load(); po=out.load()
    for y in range(h):
        s=shift(y)
        for x in range(w):
            if 0<=x-s+0<w: pass
        for x in range(w):
            nx=x-s+8
            if 0<=nx<w+12: po[nx,y]=px[x,y]
    return out
def reshear(u,w=128):
    out=Image.new('RGBA',(u.size[0],u.size[1]),(0,0,0,0)); pu=u.load(); po=out.load()
    for y in range(u.size[1]):
        s=shift(y)
        for x in range(u.size[0]):
            nx=x+s-8
            if 0<=nx<u.size[0]: po[nx,y]=pu[x,y]
    return out
def white(p): return p[3]>60 and p[0]>140
def glyphs(u):
    pu=u.load(); W=u.size[0]
    colw=[any(white(pu[x,y]) for y in range(4,12)) for x in range(W)]
    starts=[x for x in range(W) if colw[x] and (x==0 or not colw[x-1])]
    return starts,colw
if __name__=='__main__':
    for n in sys.argv[1:]:
        u=unshear(load(n)); st,cw=glyphs(u)
        print('%-8s'%n,''.join('#' if c else '.' for c in cw), st)
