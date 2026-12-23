import struct,os,sys,collections
name,want=sys.argv[1],int(sys.argv[2]); f=open(os.path.expanduser('~/dos-mister/src/frames/%s.dosf'%name),'rb')
while True:
    h=f.read(176)
    if len(h)<176: break
    m,n,b,pc=struct.unpack_from('<4I',h); f.seek(b*(8+0xb0)+0xa4000+0x1000,1); p=f.read(pc*380); f.seek(256*384*4,1)
    if n!=want: continue
    print("frame",n,"polys",pc)
    g=None; c=0
    def out():
        if g: print("%4d x%3d attr %08x tex %08x pal %x T%d vc%d box %d,%d-%d,%d z %.0f"%(g[0],c,*g[1],*g[2]))
    for i in range(pc):
        q=p[i*380:i*380+380]; a,t,pal,tr,vc=struct.unpack_from('<IIIiI',q); vs=[struct.unpack_from('<9f',q,20+36*k) for k in range(vc)]
        k=(a,t,pal,tr&1,vc); xs=[v[0] for v in vs]; ys=[v[1] for v in vs]; bx=[min(xs),min(ys),max(xs),max(ys),vs[0][2]]
        if g and g[1]==k and g[2][4]==bx[4]: g[2][:4]=[min(g[2][0],bx[0]),min(g[2][1],bx[1]),max(g[2][2],bx[2]),max(g[2][3],bx[3])]; c+=1
        else: out(); g=[i,k,bx]; c=1
    out(); break
