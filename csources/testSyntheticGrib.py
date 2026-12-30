"""Generate independent GRIB2 fixtures and verify canonical values."""
import math, pathlib, struct, subprocess, tempfile, sys
EXE = str(pathlib.Path(sys.argv[1] if len(sys.argv)>1 else "./testReadGrib0").resolve())
def u32(x): return struct.pack(">I", x)
def u16(x): return struct.pack(">H", x)
def signed(x, n): return (abs(x) | ((1 << (8*n-1)) if x < 0 else 0)).to_bytes(n,"big")
def sec(n,b): return u32(len(b)+5)+bytes([n])+b
def message(scan=0, param=2, disc=0, cat=2, hour=0, base=0, missing=(), packing=0, ni=3, nj=2, west=-5, south=-40, bscale=-1, dscale=0, nbits=8, statistical=False):
    # Independent canonical grid: SW=base, increment east by 1, north by 10.
    # Enumerate physical coordinates in the order specified by scanning flags.
    iorder=list(range(ni)); jorder=list(range(nj))
    if scan & 0x80: iorder.reverse()
    if not scan & 0x40: jorder.reverse()
    indices=[]
    if scan & 0x20:
        for i,x in enumerate(iorder):
            indices.extend((x,y) for y in (jorder[::-1] if scan&16 and i%2 else jorder))
    else:
        for j,y in enumerate(jorder):
            indices.extend((x,y) for x in (iorder[::-1] if scan&16 and j%2 else iorder))
    coords=lambda xy:(signed(round((south+xy[1])*1e6),4),signed(round((((west+xy[0]+180)%360)-180)*1e6),4))
    lat0,lon0=coords(indices[0]); lat1,lon1=coords(indices[-1])
    s1=u16(7)+u16(0)+bytes([2,0,1])+u16(2026)+bytes([12,30,0,0,0,0,1])
    g=bytes([6])+bytes(15)+u32(ni)+u32(nj)+u32(0)+u32(0xffffffff)+lat0+lon0+bytes([48])+lat1+lon1+u32(1000000)+u32(1000000)+bytes([scan])
    s3=bytes([0])+u32(ni*nj)+bytes([0,0])+u16(0)+g
    t=bytes([cat,param,2,0,0])+u16(0)+bytes([0,1])+signed(hour,4)+bytes([103,0])+u32(10)+bytes([255,255])+u32(0xffffffff)
    if statistical:
        t+=u16(2026)+bytes([12,30,hour+6,0,0])+bytes([1])+u32(0)+bytes(12)
    s4=u16(0)+u16(8 if statistical else 0)+t
    present=[xy not in missing for xy in indices]
    raw=[base+2*(x+10*y) for (x,y),p in zip(indices,present) if p]
    # constant fields (nbits=0) are decoded from reference.
    ref=0.0 if nbits else float(base)
    s5=u32(len(raw))+u16(packing)+struct.pack(">f",ref)+signed(bscale,2)+signed(dscale,2)+bytes([nbits,0])
    def bitbytes(bits):
        bits=bits+[0]*((-len(bits))%8)
        return bytes(sum(bits[k+i]<<(7-i) for i in range(8)) for k in range(0,len(bits),8))
    s6=bytes([0])+bitbytes([int(x) for x in present]) if missing else bytes([255])
    s7=bitbytes([(v>>k)&1 for v in raw for k in range(nbits-1,-1,-1)])
    body=sec(1,s1)+sec(3,s3)+sec(4,s4)+sec(5,s5)+sec(6,s6)+sec(7,s7)+b"7777"
    return b"GRIB"+bytes([0,0,disc,2])+struct.pack(">Q",len(body)+16)+body
def check(data, expected=None, flow="wind", fail=False):
    with tempfile.TemporaryDirectory() as d:
        path=pathlib.Path(d)/"input.grb"; out=pathlib.Path(d)/"out.bin";path.write_bytes(data)
        r=subprocess.run([EXE,flow,str(path),str(out)],capture_output=True,text=True)
        if fail:
            assert r.returncode != 0, (r.stdout,r.stderr)
        else:
            assert r.returncode == 0, (r.stdout,r.stderr)
            actual=list(struct.iter_unpack("=ffff",out.read_bytes()))
            assert len(actual)==len(expected), (actual,expected)
            for a,b in zip(actual,expected):
                assert all(math.isclose(x,y,abs_tol=1e-6) for x,y in zip(a,b)), (a,b)
        return r.stdout
# All 16 supported scanning flag combinations; asymmetric 3x2 grid.
for scan in range(0,256,16):
    data=message(scan=scan)+message(scan=scan,param=3,base=20)
    expected=[(x+10*y,10+x+10*y,0,0) for y in range(2) for x in range(3)]
    check(data,expected)
# Cross Greenwich +180 and reversed directions, positive latitude as well
for west,south in [(-1,40),(179,20),(359,-20)]:
    check(message(scan=128,west=west,south=south)+message(scan=128,west=west,south=south,param=3,base=20),expected)
# RTOFS: bitmap, component mapping, out-of-order time steps, negative scale (E=-1).
data=b"".join(message(scan=64,param=p,disc=10,cat=1,hour=h,base=b,missing=((1,0),)) for p,b in [(2,0),(3,20)] for h in [6,0])
exp=[((0.001,0.001,0,0) if (x,y)==(1,0) else (x+10*y,10+x+10*y,0,0)) for h in [0,6] for y in range(2) for x in range(3)]
meta=check(data,exp,"current")
assert "steps=0 6" in meta and "ucurr vcurr" in meta
# Constant field and decimal scale.
check(message(nbits=0,base=10,dscale=1)+message(param=3,nbits=0,base=20,dscale=1),[(1,2,0,0)]*6)
# PDT 4.8 uses end hour, not beginning hour, e.g. gust max 0-6.
data=message(hour=6)+message(param=3,hour=6,base=20)+message(param=22,statistical=True,base=40)
check(data,[(x+10*y,10+x+10*y,0,20+x+10*y) for y in range(2) for x in range(3)])
# Rejections: missing/duplicate components, unsupported packing, truncated/invalid marker,
# wrong edition, staggered scanning, mixed geometry.
a=message(); b=message(param=3)
for bad in [a,a+a+b,a+message(param=3,packing=3), (a+b)[:-1],a+b+b"oops",
            a[:7]+b"\x01"+a[8:]+b, a+message(param=3,scan=1), a+message(param=3,west=-8)]:
    check(bad,fail=True)
print("30 synthetic checks passed (16 scans, 3 geographic variants, current/bitmap, constant, statistical, 8 failures)")
