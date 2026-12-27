import struct, sys, os
src, outdir = sys.argv[1], sys.argv[2]
d = open(src, 'rb').read()
segs = [struct.unpack('<II', d[12+i*8:20+i*8]) for i in range(5)]
bd = segs[0][0]
flags, count = struct.unpack('<II', d[bd:bd+8])
es = struct.unpack('<I', d[bd+72:bd+76])[0]
md = segs[1][0]; sk = segs[2][0]; data = segs[4][0]
BA = [929, 1487, 1280, 2230, 8917, 8192, 4459, 5945, 2304, 1536, 1485, 1008, 2731, 4096, 6827, 5462, 1280]
AB = [12000, 24000, 4000, 6000, 8000, 20000, 2500]
for i in range(count):
    fd, fmt, off, ln = struct.unpack('<IIII', d[md+i*es:md+i*es+16])
    tag = fmt & 3; ch = (fmt >> 2) & 7; rate = (fmt >> 5) & 0x3ffff; ba = (fmt >> 23) & 0xff
    blk = BA[ba & 0x1f]; avg = AB[ba >> 5]
    toff = struct.unpack('<I', d[sk+i*4:sk+i*4+4])[0]
    p = sk + count*4 + toff
    n = struct.unpack('<I', d[p:p+4])[0]
    dpds = d[p+4:p+4+n*4]
    wfx = struct.pack('<HHIIHHH', 0x161, ch, rate, avg, blk, 16, 0)
    body = b'XWMA' + b'fmt ' + struct.pack('<I', len(wfx)) + wfx + b'dpds' + struct.pack('<I', len(dpds)) + dpds + b'data' + struct.pack('<I', ln) + d[data+off:data+off+ln]
    open(os.path.join(outdir, f'track{i}.xwma'), 'wb').write(b'RIFF' + struct.pack('<I', len(body)) + body)
    print(i, ch, rate, blk, avg, n, round((fd >> 4) / rate, 1), 's')
