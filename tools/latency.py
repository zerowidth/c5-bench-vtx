"""One capture (60 ms) with a TX backoff step fired mid-capture; prints the amplitude envelope around the step."""
import os, sys, time, threading, importlib.util, struct, math, serial
spec = importlib.util.spec_from_file_location("iqcap", os.environ.get("IQCAP") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../C5VRX/p4usb/tools/iqcap.py"))
iqcap = importlib.util.module_from_spec(spec); spec.loader.exec_module(iqcap)
GAIN, P0, P1 = sys.argv[1:4]
tx = serial.Serial(os.environ.get("PORT") or sys.exit("set PORT to the C5's serial port"), 115200, timeout=0.2)
def txc(c): tx.write(c.encode() + b"\r\n"); time.sleep(0.15); tx.read(4096)
p4 = iqcap.open_console(iqcap.find_port(None)); iqcap.run(p4, "", 3)
try:
    txc(f"wifiscwout -e 1 -c 165 -p {P0}")
    iqcap.run(p4, "iq start 5825 2", 120); iqcap.run(p4, f"c5 send gain {GAIN}", 5)
    txc(f"wifiscwout -e 1 -c 165 -p {P0}")
    t = threading.Timer(0.02, lambda: tx.write(f"wifiscwout -e 1 -c 165 -p {P1}\r\n".encode()))
    t.start(); iqcap.run(p4, "iq 2400000", 10); raw, _ = iqcap.download(p4); t.join()
finally:
    txc("wifiscwout -e 0 -c 165")
w = struct.unpack("<%dH" % (len(raw) // 2), raw)
s8 = lambda v: v - 256 if v > 127 else v
mag = [math.hypot(s8(x & 255), s8(x >> 8)) for x in w]
B = 2000  # 50 us at 40 MS/s, one beat of the 20 kHz offset
env = [sum(mag[i:i + B]) / B for i in range(0, len(mag) - B, B)]
top = max(env)
for i, e in enumerate(env):
    if i % 100 == 0 or (i and abs(e - env[i - 1]) > 0.05 * top): print(f"{i * B / 40e3:7.2f} ms  {e:6.2f}")
