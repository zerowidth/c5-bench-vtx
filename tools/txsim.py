"""Check the NTSC transmitter offline: decode a P4 I/Q capture, or simulate the C5's FM output from a frame dumped by ntsc_dump.
Needs numpy, scipy and pillow.
usage: txsim.py capture IQ.bin OUT.png [--keep-dc]
       txsim.py sim FRAME.bin OFF.txt OUT.png [drift=0.57]   (OFF.txt: the store schedule the code was generated from, before drift)
Both print the chroma phase against the burst across a bars line, which should stay flat."""
import sys
import numpy as np
from scipy import signal
from PIL import Image

FS = 40e6
FSC = 315e6 / 88
HL = 7626.69        # CPU cycles per half line
KHZ_PER_LSB = 150.4  # NCO step of one 10-bit word, measured from cap/nt4.bin
L = int(round(63.5556e-6 * FS))
BARS = [(.75, .75, .75), (.75, .75, 0), (0, .75, .75), (0, .75, 0), (.75, 0, .75), (.75, 0, 0), (0, 0, .75), (0, 0, 0)]


def load_iq(path, keep_dc=False):
    w = np.fromfile(path, dtype="<u2")
    z = ((w & 255).astype(np.int8) + 1j * (w >> 8).astype(np.int8))[64:]
    return z if keep_dc else z - z.mean()  # the October receiver had a DC offset that beat with the carrier


def fm(z):
    return np.angle(z[1:] * np.conj(z[:-1])) * FS / 2 / np.pi / 1e6


def simulate(frame, off, drift, halves=2100, hl=HL):
    """C5 NCO frequency held between real store times (240 MHz grid), FM, averaged to 40 MS/s."""
    samp = np.fromfile(frame, dtype="<i2").reshape(-1, 456)
    toff = np.asarray(off[:456]) + drift * np.minimum(np.arange(456) // 24, 18)
    h = np.arange(halves)[:, None]
    ts = np.round(h * hl + toff).astype(int).ravel()
    n = int(round(halves * hl))
    v = samp[np.arange(halves) % len(samp)].ravel() * KHZ_PER_LSB * 1e3
    fr = np.repeat(v, np.diff(np.append(ts, n)))
    z = np.exp(1j * np.cumsum(fr) / 240e6 * 2 * np.pi)
    return z[: len(z) // 6 * 6].reshape(-1, 6).mean(1)


def decode(f, out):
    img, chroma = decode_lines(f)
    Image.fromarray(img).resize((720, 2 * len(img)), Image.NEAREST).save(out)
    return chroma


def decode_lines(f, quiet=False):
    """Decode one field from FM: an RGB image of 720 by up to 262 lines from the first vsync, and each line's chroma."""
    v = signal.filtfilt(signal.firwin(63, 5e6, fs=FS), 1, f)
    low = v < (np.percentile(v, 1) + np.percentile(v, 20)) / 2  # between sync tip and blanking
    ed, en = np.flatnonzero(~low[:-1] & low[1:]), np.flatnonzero(low[:-1] & ~low[1:])
    pulses = [(e, (en[en > e][0] - e) / FS * 1e6) for e in ed if np.any(en > e)]
    hs = [e for e, wd in pulses if 4 < wd < 5.5]
    v0 = [e for e, wd in pulses if wd > 20][0]
    tip = np.median([np.median(v[h + 40:h + 150]) for h in hs])
    blank = np.median([np.median(v[h - 50:h - 6]) for h in hs if h > 60])
    ire = (v - blank) / ((blank - tip) / 40)
    lines = [h for h in hs if h > v0 and h + L < len(ire)][:262]
    t = np.arange(L) / FS
    car = np.exp(-2j * np.pi * FSC * t)
    lpc, lpy = signal.firwin(41, 1.3e6, fs=FS), signal.firwin(41, 2.8e6, fs=FS)
    bw = slice(int(5.8e-6 * FS), int(7.3e-6 * FS))
    xs = np.linspace(9.43e-6 * FS, 62.08e-6 * FS, 720)
    img, chroma = [], []
    for h in lines:
        seg = ire[h:h + L]
        c = 2 * signal.filtfilt(lpc, 1, seg * car)
        c *= -np.exp(-1j * np.angle(np.mean(c[bw])))  # burst sits on -U
        chroma.append(c)
        y = (np.interp(xs, np.arange(L), signal.filtfilt(lpy, 1, seg)) - 7.5) / 92.5
        u, w = np.interp(xs, np.arange(L), c.real) / 92.5 / 0.492, np.interp(xs, np.arange(L), c.imag) / 92.5 / 0.877
        g = -(0.299 * w + 0.114 * u) / 0.587
        img.append(np.stack([y + w, y + g, y + u], -1))
    if not quiet: print("%d lines, %.4f MHz/IRE, blanking %+.2f MHz" % (len(lines), (blank - tip) / 40, blank))
    return (np.clip(np.array(img), 0, 1) * 255).astype(np.uint8), np.array(chroma)


def phase_report(chroma):
    """Chroma phase against an ideal bars line, through the same filter, over the bars section."""
    t = np.arange(L) / FS
    us, w = t * 1e6, 2 * np.pi * FSC * t
    y = np.zeros(L)
    b = (us >= 5.3) & (us < 7.82)
    y[b] = -20 * np.sin(w[b])
    a = (us >= 9.43) & (us < 62.08)
    rgb = np.array(BARS)[((us[a] - 9.43) * 754 / 52.65).astype(int) * 8 // 754]
    Y = rgb @ [.299, .587, .114]
    y[a] = 7.5 + 92.5 * Y + 92.5 * (.492 * (rgb[:, 2] - Y) * np.sin(w[a]) + .877 * (rgb[:, 0] - Y) * np.cos(w[a]))
    c = 2 * signal.filtfilt(signal.firwin(41, 1.3e6, fs=FS), 1, y * np.exp(-2j * np.pi * FSC * t))
    c *= -np.exp(-1j * np.angle(np.mean(c[int(5.8e-6 * FS):int(7.3e-6 * FS)])))
    m = chroma[25:95].mean(0)
    print("bar  phase error at 1/4 and 3/4 of the bar (deg)")
    for k in range(1, 7):
        e = [np.degrees(np.angle(m[i] / c[i])) for i in (int((9.43 + 52.65 * (k + q) / 8) * 1e-6 * FS) for q in (.25, .75))]
        print("%d    %+6.1f %+6.1f" % (k, *e))


if __name__ == "__main__":
    if sys.argv[1] == "capture":
        ch = decode(fm(load_iq(sys.argv[2], "--keep-dc" in sys.argv)), sys.argv[3])
    else:
        drift = float(sys.argv[5]) if len(sys.argv) > 5 else 0.57
        ch = decode(fm(simulate(sys.argv[2], np.loadtxt(sys.argv[3]), drift)), sys.argv[4])
    phase_report(ch)
