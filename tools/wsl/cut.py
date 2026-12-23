import struct,sys,os
want=set(map(int,sys.argv[3:])); f=open(sys.argv[1],'rb'); o=open(sys.argv[2],'wb')
while True:
    h=f.read(176)
    if len(h)<176: break
    m,n,b,pc=struct.unpack_from('<4I',h); s=b*(8+0xb0)+0xa4000+0x1000+pc*380+256*384*4
    if n in want: o.write(h+f.read(s)); print(n,pc)
    else: f.seek(s,1)
