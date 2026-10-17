"""TX the test pattern while the P4's own decoder is tuned to 5825 MHz, grab its JPEG over the console, restore the decoder to 5769."""
import sys, time, re, base64, importlib.util, serial
spec = importlib.util.spec_from_file_location("iqcap", "/Users/nathan/Documents/projects/fpv/C5VRX/p4usb/tools/iqcap.py")
iqcap = importlib.util.module_from_spec(spec); spec.loader.exec_module(iqcap)
ms, backoff, span, base, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4], sys.argv[5]
extra = sys.argv[6:]
tx = serial.Serial("/dev/cu.usbmodem11201", 115200, timeout=0.2)
def txc(c, wait=0.15):
    tx.write(c.encode() + b"\r\n"); time.sleep(wait); return tx.read(4096).decode(errors="replace")
p4 = iqcap.open_console(iqcap.find_port("/dev/cu.usbmodemE8F60AE52E3D1")); iqcap.run(p4, "", 3)
try:
    txc("wifiscwout -e 1 -c 165 -p %d" % backoff)
    print(iqcap.run(p4, "decode on 5825", 30).strip()[-200:])
    for e in extra: print(iqcap.run(p4, e, 5).strip())
    time.sleep(0.5)
    tx.write(("fmtv %d %s %s\r\n" % (ms, span, base)).encode())
    time.sleep(1.5)
    print(iqcap.run(p4, "decode", 5).strip())
    print(iqcap.run(p4, "video", 5).strip())
    g = iqcap.run(p4, "video grab", 20)
    b = re.sub(r"[^A-Za-z0-9+/=]", "", "".join(l for l in g.splitlines() if re.fullmatch(r"[A-Za-z0-9+/=]{40,}", l.strip())))
    if b: open(out, "wb").write(base64.b64decode(b)); print("wrote", out)
    else: print("no jpeg:", g[:300])
finally:
    time.sleep(max(0, ms/1000 - 2.2)); txc("wifiscwout -e 0 -c 165")
    print(iqcap.run(p4, "decode on 5769", 30).strip()[-120:])
