import struct,sys,os,zlib
# sheet.py out.png COLS STEP names...: the software game screens, three quarters size
out,cols,step=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]); L=[];last=-9999
xs=[x*4//3 for x in range(192)]
for name in sys.argv[4:]:
    f=open(os.path.expanduser('~/dos-mister/src/frames/%s.dosf'%name),'rb')
    while True:
        h=f.read(176)
        if len(h)<176: break
        m,n,b,pc=struct.unpack_from('<4I',h); f.seek(b*(8+0xb0)+0xa4000+0x1000+pc*380+256*192*4,1); d=f.read(256*192*4)
        if len(d)<256*192*4: break
        if n-last>=step:
            last=n; rows=[]
            for y in range(144):
                r=d[(y*4//3)*1024:(y*4//3)*1024+1024]; rows.append(b''.join(r[x*4:x*4+3] for x in xs))
            L.append((n,rows))
print([n for n,_ in L]); W=cols*194; o=[]
for r in range(0,len(L),cols):
    g=L[r:r+cols]
    for y in range(144): o.append(b'\0'+b''.join(i[1][y]+b'\xff\0\xff'*2 for i in g)+b'\0'*(582*(cols-len(g))))
    o+=[b'\0'+b'\xff\0\xff'*W]*2
c=lambda t,b: struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
open(out,'wb').write(b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>2I5B',W,len(o),8,2,0,0,0))+c(b'IDAT',zlib.compress(b''.join(o),3))+c(b'IEND',b''))
