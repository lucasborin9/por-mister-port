import sys,struct,zlib
out,*fs=sys.argv[1:]; rows=[];W=0
for f in fs:
    b=open(f,'rb').read(); p=b.split(b'\n',3) if b[2:3]==b'\n' else None
    t=b.split(None,4); w,h=int(t[1]),int(t[2]); d=b[-w*h*3:]; W=w
    rows+=[b'\0'+d[y*w*3:(y+1)*w*3] for y in range(h)]+[b'\0'+b'\xff\0\xff'*w]*3
c=lambda t,b: struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
open(out,'wb').write(b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>2I5B',W,len(rows),8,2,0,0,0))+c(b'IDAT',zlib.compress(b''.join(rows),6))+c(b'IEND',b'')); print(W,len(rows))
