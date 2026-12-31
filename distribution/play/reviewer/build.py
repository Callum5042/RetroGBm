#!/usr/bin/env python3
"""Build the original reviewer cartridge. RGBDS uses no external assets."""
from pathlib import Path
import random, subprocess, tempfile, sys
root = Path(__file__).resolve().parent
build = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "BeaconFerry.gb"
# Original four-colour dusk harbour: moon, two ridges, lighthouse, pier, waves.
image = [[0] * 160 for _ in range(144)]
def pixel(x, y, c):
    if 0 <= x < 160 and 0 <= y < 144: image[y][x] = c
def rect(x, y, w, h, c):
    for j in range(y, y+h):
        for i in range(x, x+w): pixel(i,j,c)
rect(0, 0, 160, 67, 1)
for y in range(64):
    for x in range(160):
        if (x-105)**2 + (y-28)**2 < 15**2: pixel(x,y,0)
rng = random.Random(1234)
for i in range(32):
    x,y = rng.randrange(160),rng.randrange(4,57)
    pixel(x,y,0)
for level, col, base, span in [(1,1,66,19),(2,2,80,14)]:
    h = [base+rng.randrange(-span,span) for _ in range(12)]
    for x in range(160):
        seg=x//16; t=x%16; y=(h[seg]*(16-t)+h[seg+1]*t)//16
        rect(x,y,1,100-y,col)
rect(28,46,6,50,3); rect(26,45,10,3,3); rect(27,40,8,5,3)
rect(29,41,4,3,0);rect(29,36,4,4,3);rect(30,32,2,5,3)
for x,y in [(10,85),(42,80),(56,87),(132,86),(144,78)]:
    rect(x,y,10,100-y,3); rect(x+2,y+4,2,2,0); rect(x+6,y+4,2,2,0)
rect(0,100,160,44,1);rect(0,99,160,2,3)
for i in range(95):
    x,y=rng.randrange(160),rng.randrange(102,144)
    rect(x,y,rng.randrange(2,8),1,0 if 83<x<126 or i%4==0 else 2)
for x in range(0,60,9): rect(x,94,2,15,3)
rect(0,93,59,2,3)
def tile(rows):
    return bytes(n for row in rows for n in (sum((v&1)<<(7-i) for i,v in enumerate(row)),sum(((v>>1)&1)<<(7-i) for i,v in enumerate(row))))
def sprite(lines): return tile([[int(v) for v in row] for row in lines])
tiles=[sprite(["00000000","00003000","00033000","00003000","00333300","33000033","03333330","00000000"]),sprite(["00033000","00011000","00033000","00333300","00033000","00333300","00000000","00000000"])]
idx={}
mapping=bytearray()
for cy in range(18):
    for cx in range(20):
        t=tile([row[cx*8:cx*8+8] for row in image[cy*8:cy*8+8]])
        if t not in idx: idx[t]=len(tiles); tiles.append(t)
        mapping.append(idx[t])
    mapping.extend([2]*12)
assert len(tiles)<=256
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp); (p/"tiles.bin").write_bytes(b''.join(tiles)); (p/"map.bin").write_bytes(mapping)
    subprocess.run(['rgbasm','-o','beacon.o',str(root/'beacon.asm')],cwd=p,check=True)
    subprocess.run(['rgblink','-o','beacon.gb','beacon.o'],cwd=p,check=True)
    data=bytearray((p/'beacon.gb').read_bytes()); data.extend(bytes(32768-len(data)))
    assert len(data)==32768 and not any(data[0x104:0x134])
    data[0x14d]=(-sum(data[0x134:0x14d])-25)&255
    data[0x14e:0x150]=(sum(data)%65536).to_bytes(2,'big')
    build.write_bytes(data)
print(f'{build}: {len(tiles)} original tiles, 32 KiB')
