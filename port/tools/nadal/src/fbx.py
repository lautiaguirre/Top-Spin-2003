import struct,zlib,sys
def parse(d):
    ver=struct.unpack_from('<I',d,23)[0]; big=ver>=7500
    def node(o):
        if big: e,n,pl=struct.unpack_from('<QQQ',d,o); o+=24
        else: e,n,pl=struct.unpack_from('<III',d,o); o+=12
        l=d[o]; o+=1
        if e==0: return None,o
        name=d[o:o+l].decode(); o+=l; props=[]; q=o
        for _ in range(n):
            t=chr(d[q]); q+=1
            if t in 'YCIFDL':
                f={'Y':'<h','C':'<?','I':'<i','F':'<f','D':'<d','L':'<q'}[t]
                props.append(struct.unpack_from(f,d,q)[0]); q+=struct.calcsize(f)
            elif t in 'SR':
                k=struct.unpack_from('<I',d,q)[0]; q+=4; v=d[q:q+k]; q+=k
                props.append(v if t=='R' else v.decode('utf8','replace'))
            else:
                k,enc,cl=struct.unpack_from('<III',d,q); q+=12
                raw=d[q:q+cl]; q+=cl
                if enc: raw=zlib.decompress(raw)
                c={'f':'f','d':'d','l':'q','i':'i','b':'b'}[t]
                props.append(struct.unpack('<%d%s'%(k,c),raw))
        o+=pl; ch=[]
        while o<e:
            c,o=node(o)
            if c is None: break
            ch.append(c)
        return (name,props,ch),e
    o=27; out=[]
    while o<len(d)-200:
        n,o=node(o)
        if n is None: break
        out.append(n)
    return ver,out
if __name__=='__main__':
    ver,ns=parse(open(sys.argv[1],'rb').read()); print(ver)
    def sh(n,k,mx):
        ps=[(p[:60] if isinstance(p,(str,bytes)) else (len(p),p[:4]) if isinstance(p,tuple) else p) for p in n[1]]
        print('  '*k+n[0],ps)
        if k<mx:
            for c in n[2][:60]: sh(c,k+1,mx)
    for n in ns: sh(n,0,3 if n[0]!='Connections' else 1)
