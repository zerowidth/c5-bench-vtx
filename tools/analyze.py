import sys, math, cmath, struct
def fft(x):
    n=len(x)
    if n==1: return x
    e=fft(x[0::2]); o=fft(x[1::2])
    t=[cmath.exp(-2j*math.pi*k/n)*o[k] for k in range(n//2)]
    return [e[k]+t[k] for k in range(n//2)]+[e[k]-t[k] for k in range(n//2)]
def analyze(path, fs=40e6, N=2048, blocks=24):
    d=open(path,'rb').read(); words=struct.unpack('<%dH'%(len(d)//2), d)
    def s8(v): return v-256 if v>127 else v
    iq=[complex(s8(w&255), s8(w>>8)) for w in words[64:64+N*blocks*2]]
    win=[0.5-0.5*math.cos(2*math.pi*k/N) for k in range(N)]
    acc=[0.0]*N; cnt=0
    for b in range(0,len(iq)-N+1,N):
        blk=iq[b:b+N]; m=sum(blk)/N
        sp=fft([(blk[k]-m)*win[k] for k in range(N)])
        for k in range(N): acc[k]+=abs(sp[k])**2
        cnt+=1
    ps=[a/cnt for a in acc]
    kpk=max(range(N), key=lambda k: ps[k])
    srt=sorted(ps); med=srt[N//2]
    f=(kpk if kpk<N//2 else kpk-N)*fs/N/1e6
    rms=math.sqrt(sum(abs(v)**2 for v in iq)/len(iq)/2)
    clip=sum(1 for v in iq if abs(v.real)>=127 or abs(v.imag)>=127)/len(iq)
    return f, 10*math.log10(ps[kpk]/med), rms, clip, 10*math.log10(ps[kpk])
if __name__=="__main__":
    for p in sys.argv[1:]:
        f,snr,rms,clip,ab=analyze(p); print(f"{p.split('/')[-1]}: abs {ab:.1f} dB, peak {f:+.3f} MHz, {snr:.1f} dB over median, rms {rms:.1f}, clip {clip*100:.2f}%")
