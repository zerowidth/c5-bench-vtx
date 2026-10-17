import sys, struct, math, collections
d=open(sys.argv[1],'rb').read(); w=struct.unpack('<%dH'%(len(d)//2),d)
s8=lambda v: v-256 if v>127 else v
x=[complex(s8(a&255),s8(a>>8)) for a in w[64:]]
fs=40e6; avg=int(sys.argv[2]) if len(sys.argv)>2 else 40
f=[]
for i in range(0,len(x)-avg,avg):
    acc=sum(x[j+1]*x[j].conjugate() for j in range(i,i+avg))
    f.append(math.atan2(acc.imag,acc.real)*fs/2/math.pi/1e6)
h=collections.Counter(round(v*2)/2 for v in f)
for k in sorted(h): print(f"{k:+6.1f} MHz {h[k]}")
