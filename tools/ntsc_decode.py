"""Decode a frame of NTSC words (uint16 little endian, 4x subcarrier) into a colour PNG; checks the encoder offline.
usage: ntsc_decode.py frame.bin out.png [base=2048] [wpi=0.5]"""
import sys, struct, zlib, math

def png(path, w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    def ch(t, d): c = struct.pack(">I", len(d)) + t + d; return c + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))

d = open(sys.argv[1], "rb").read()
w = struct.unpack("<%dH" % (len(d) // 2), d)
base = float(sys.argv[3]) if len(sys.argv) > 3 else 2048
wpi = float(sys.argv[4]) if len(sys.argv) > 4 else 0.5
ire = [(v - base) / wpi for v in w]
N = len(ire)
# hsync leading edges: crossings of -30 IRE going down that are followed by 4 us of sync
edges = [i for i in range(1, N - 70) if ire[i - 1] > -30 >= ire[i] and all(ire[i + k] < -30 for k in range(2, 60))]
# a normal hsync is followed by a 910-sample-later one
lines = [e for e in edges if any(abs((o - e) - 910) <= 1 for o in edges) or any(abs((e - o) - 910) <= 1 for o in edges)]
print("sync-like edges", len(edges), "line starts", len(lines))
SIN = (0, 1, 0, -1); COS = (1, 0, -1, 0)
rows = []
for e in lines:
    if e + 910 > N: continue
    # burst: project samples 80..108 on absolute-phase sin/cos
    bs = bc = 0.0
    for n in range(80, 108):
        m = (e + n) & 3; v = ire[e + n]
        bs += v * SIN[m]; bc += v * COS[m]
    mag = math.hypot(bs, bc)
    # burst amplitude (peak) = 2*mag/28; chroma in the same units
    ang = math.atan2(bc, bs)  # burst = -sin: reference angle
    ref_s, ref_c = math.cos(ang), math.sin(ang)
    px = []
    for x in range(0, 754, 2):
        n0 = 135 + x
        # average over 4 samples centred on the pixel pair: luma = mean, chroma by quadrature sums
        seg = [ire[e + n0 - 1 + k] for k in range(4)]
        ms = [(e + n0 - 1 + k) & 3 for k in range(4)]
        y = sum(seg) / 4
        cs = sum(seg[k] * SIN[ms[k]] for k in range(4)) / 2
        cc = sum(seg[k] * COS[ms[k]] for k in range(4)) / 2
        px.append((y, cs, cc))
    rows.append((e, mag, ang, px))
print("lines decoded", len(rows), "burst mag/phase line 100:", rows[100][1] * 2 / 28, math.degrees(rows[100][2]))
H = 240
img = bytearray(377 * 2 * H * 3 // 2)
W = 377
img = bytearray(W * H * 3)
def clamp(v): return 0 if v < 0 else 255 if v > 255 else int(v)
k = 0
for e, mag, ang, px in rows:
    ln = (k % 253) + 10; k += 1
    y0 = ln - 21
    if k <= 253 and 0 <= y0 < H or (k > 253 and 0 <= y0 < H and False):
        # amplitude of burst (peak) normalises chroma
        bamp = mag * 2 / 28
        for x, (y, cs, cc) in enumerate(px[:W]):
            # chroma in burst-relative axes: burst is -U axis. rotate by burst angle
            # sample = U sin + V cos; burst = -20 sin: (bs, bc) measured = (-B, 0) rotated to ang
            bsx, bcx = math.cos(ang), math.sin(ang)  # direction of -U axis in (s,c) plane
            u = -(cs * bsx + cc * bcx) / bamp * 20 / 92.5 / 1.0 if bamp else 0
            v = -(cc * bsx - cs * bcx) / bamp * 20 / 92.5 if bamp else 0
            yy = (y - 7.5) / 92.5
            # undo U, V scaling to B-Y, R-Y
            by = u / 0.492; ry = v / 0.877
            gy = -(0.299 * ry + 0.114 * by) / 0.587
            r = yy + ry; g = yy + gy; b = yy + by
            i = (y0 * W + x) * 3
            img[i] = clamp(r * 255 / 0.75 * 0.75); img[i + 1] = clamp(g * 255 / 0.75 * 0.75); img[i + 2] = clamp(b * 255 / 0.75 * 0.75)
png(sys.argv[2], W, H, img)
print("wrote", sys.argv[2])
