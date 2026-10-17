"""Print the RF envelope of a P4 I/Q capture (40 MS/s) in dB relative to its maximum, every STEP ms. usage: env.py cap.bin [step_ms=2]"""
import sys, struct, math
d = open(sys.argv[1], "rb").read()
w = struct.unpack("<%dH" % (len(d) // 2), d)
step = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0
n = int(step * 40000)
def s8(v): return v - 256 if v > 127 else v
rows = []
for i in range(64, len(w) - n, n):
    p = sum(s8(x & 255) ** 2 + s8(x >> 8) ** 2 for x in w[i:i + n]) / n
    rows.append(p)
m = max(rows)
for k, p in enumerate(rows):
    print("%5.1f ms %6.1f dB %s" % (k * step, 10 * math.log10(p / m), "#" * int(max(0, 60 + 10 * math.log10(p / m)))))
