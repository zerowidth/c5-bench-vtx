"""Backoff sweep with the C5 receiver's gain held fixed. Needs the P4 (iqcap.py's console helpers) and the test C5."""
import os, sys, time, importlib.util, math, serial
spec = importlib.util.spec_from_file_location("iqcap", os.environ.get("IQCAP") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../C5VRX/p4usb/tools/iqcap.py"))
iqcap = importlib.util.module_from_spec(spec); spec.loader.exec_module(iqcap)
sys.path.insert(0, __file__.rsplit("/", 1)[0])
from analyze import analyze

CHAN, MHZ, GAIN = "165", "5825", int(sys.argv[1])
steps = [int(x) for x in sys.argv[2:]]
tx = serial.Serial(os.environ.get("PORT") or sys.exit("set PORT to the C5's serial port"), 115200, timeout=0.2)
def txc(c):
    tx.write(c.encode() + b"\r\n"); time.sleep(0.15); return tx.read(4096)
p4 = iqcap.open_console(iqcap.find_port(None))
iqcap.run(p4, "", 3)
def cap(path, n=500000):
    st = iqcap.run(p4, f"iq {n}", 10)
    raw, _ = iqcap.download(p4)
    open(path, "wb").write(raw)
    return st
try:
    txc(f"wifiscwout -e 1 -c {CHAN} -p 160")
    print(iqcap.run(p4, f"iq start {MHZ} 2", 120).strip().splitlines()[-2:])
    print(iqcap.run(p4, f"c5 send gain {GAIN}", 5).strip())
    for p in steps:
        txc(f"wifiscwout -e 1 -c {CHAN} -p {p}" if p >= 0 else f"wifiscwout -e 0 -c {CHAN}")
        cap(f"cap/fg{GAIN}_p{p}.bin")
        f, snr, rms, clip, ab = analyze(f"cap/fg{GAIN}_p{p}.bin")
        print(f"gain {GAIN} backoff {p:3d}: peak {f:+.3f} MHz, abs {ab:.1f} dB, {snr:.1f} over median, rms {rms:.1f}, clip {clip*100:.1f}%", flush=True)
finally:
    txc(f"wifiscwout -e 0 -c {CHAN}")
