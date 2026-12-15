"""Transmit an NTSC test pattern from the test C5 while the P4's decoder is tuned to 5825 MHz; print its status, grab its JPEG, restore 5769.
usage: p4ntsc.py OUT.jpg BACKOFF 'ntx args after the duration' [ms=3000]"""
import os, sys, time, re, base64, importlib.util, serial
spec = importlib.util.spec_from_file_location("iqcap", os.environ.get("IQCAP") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../C5VRX/p4usb/tools/iqcap.py"))
iqcap = importlib.util.module_from_spec(spec); spec.loader.exec_module(iqcap)
out, backoff, args = sys.argv[1], int(sys.argv[2]), sys.argv[3]
ms = int(sys.argv[4]) if len(sys.argv) > 4 else 3000
hold = float(sys.argv[5]) if len(sys.argv) > 5 else 1.5
tx = serial.Serial(os.environ.get("PORT") or sys.exit("set PORT to the C5's serial port"), 115200, timeout=0.2)
def txc(c, wait=0.15):
    tx.write(c.encode() + b"\r\n"); time.sleep(wait); return tx.read(4096).decode(errors="replace")
p4 = iqcap.open_console(iqcap.find_port(os.environ.get("P4_PORT"))); iqcap.run(p4, "", 3)
try:
    tx.write(("ntx 10 %s\r\n" % " ".join(args.split()[:8])).encode()); time.sleep(8); tx.read(4096)  # builds the frame tables once
    txc("wifiscwout -e 1 -c 165 -p %d" % backoff)
    print(iqcap.run(p4, "decode on 5825", 30).strip()[-200:])
    tx.write(("ntx %d %s\r\n" % (ms, args)).encode())
    time.sleep(hold)
    print(iqcap.run(p4, "decode", 5).strip())
    print(iqcap.run(p4, "video", 5).strip())
    g = iqcap.run(p4, "video grab", 20)
    b = re.sub(r"[^A-Za-z0-9+/=]", "", "".join(l for l in g.splitlines() if re.fullmatch(r"[A-Za-z0-9+/=]{40,}", l.strip())))
    if b: open(out, "wb").write(base64.b64decode(b)); print("wrote", out)
    else: print("no jpeg:", g[:300])
finally:
    time.sleep(max(0, ms / 1000 - hold - 1.7))
    print(tx.read(4096).decode(errors="replace").strip())
    txc("wifiscwout -e 0 -c 165")
    print(iqcap.run(p4, "decode on 5769", 30).strip()[-120:])
