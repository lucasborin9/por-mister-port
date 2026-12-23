import struct,os,sys
name,want=sys.argv[1],int(sys.argv[2]); pts=[tuple(map(int,a.split(','))) for a in sys.argv[3:]]
f=open(os.path.expanduser('~/dos-mister/src/frames/%s.dosf'%name),'rb')
def inside(vs,x,y):
    s=0
    for i in range(len(vs)):
        a,b=vs[i],vs[(i+1)%len(vs)]; c=(b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0])
        if c>0: s|=1
        if c<0: s|=2
    return s!=3
while True:
    h=f.read(176); 
    if len(h)<176: break
    m,n,b,pc=struct.unpack_from('<4I',h); f.seek(b*(8+0xb0)+0xa4000+0x1000,1); p=f.read(pc*380); pic=f.read(256*384*4)
    if n!=want: continue
    print("frame",n,"polys",pc,"header",h[16:80].hex())
    for x,y in pts:
        print("at",x,y,"software",pic[((192+y)*256+x)*4:((192+y)*256+x)*4+3].hex())
        for i in range(pc):
            q=p[i*380:i*380+380]; a,t,pal,tr,vc=struct.unpack_from('<IIIiI',q); vs=[struct.unpack_from('<9f',q,20+36*k) for k in range(vc)]
            if inside(vs,x+.5,y+.5): print("  %4d %s attr %08x id %2d alpha %2d tex %08x pal %x z %.0f rgb %d,%d,%d x %d-%d y %d-%d"%(i,"T" if tr&255 else "o",a,(a>>24)&63,(a>>16)&31,t,pal,vs[0][2],*vs[0][4:7],min(v[0] for v in vs),max(v[0] for v in vs),min(v[1] for v in vs),max(v[1] for v in vs)))
    break
