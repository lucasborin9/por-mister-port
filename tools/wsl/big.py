import struct,sys,os,zlib
# big.py out.png COLS name frames...: the software game screens at full size
out,cols,name=sys.argv[1],int(sys.argv[2]),sys.argv[3]; want=set(map(int,sys.argv[4:])); L=[]
f=open(os.path.expanduser('~/dos-mister/src/frames/%s.dosf'%name),'rb')
while True:
    h=f.read(176)
    if len(h)<176: break
    m,n,b,pc=struct.unpack_from('<4I',h); f.seek(b*(8+0xb0)+0xa4000+0x1000+pc*380+256*192*4,1); d=f.read(256*192*4)
    if len(d)<256*192*4: break
    if n in want: L.append((n,[b''.join(d[y*1024+x*4:y*1024+x*4+3] for x in range(256)) for y in range(192)]))
    if n>max(want): break
print([n for n,_ in L]); o=[]
for r in range(0,len(L),cols):
    g=L[r:r+cols]
    for y in range(192): o.append(b'\0'+b''.join(i[1][y]+b'\xff\0\xff'*2 for i in g)+b'\0'*(774*(cols-len(g))))
    o+=[b'\0'+b'\xff\0\xff'*(258*cols)]*2
c=lambda t,b: struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
open(out,'wb').write(b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>2I5B',258*cols,len(o),8,2,0,0,0))+c(b'IDAT',zlib.compress(b''.join(o),3))+c(b'IEND',b''))
