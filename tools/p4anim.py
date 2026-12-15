"""Run ntanim on the test C5 and grab three JPEGs from the P4 decoder (tuned to 5825 MHz) to show motion; restores 5769.
usage: p4anim.py OUT_PREFIX BACKOFF [frames=24]"""
import os, sys, time, re, base64, importlib.util, serial
spec = importlib.util.spec_from_file_location("iqcap", os.environ.get("IQCAP") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../C5VRX/p4usb/tools/iqcap.py"))
iqcap = importlib.util.module_from_spec(spec); spec.loader.exec_module(iqcap)
pre, backoff = sys.argv[1], int(sys.argv[2])
nf = sys.argv[3] if len(sys.argv) > 3 else "24"
tx = serial.Serial(os.environ.get("PORT") or sys.exit("set PORT to the C5's serial port"), 115200, timeout=0.2)
def txc(c, wait=0.15):
    tx.write(c.encode() + b"\r\n"); time.sleep(wait); return tx.read(4096).decode(errors="replace")
p4 = iqcap.open_console(iqcap.find_port(os.environ.get("P4_PORT"))); iqcap.run(p4, "", 3)
try:
    txc("wifiscwout -e 1 -c 165 -p %d" % backoff)
    print(iqcap.run(p4, "decode on 5825", 30).strip()[-120:])
    tx.write(("ntanim 20000 %s\r\n" % nf).encode())
    time.sleep(6)
    for i in range(3):
        g = iqcap.run(p4, "video grab", 20)
        b = re.sub(r"[^A-Za-z0-9+/=]", "", "".join(l for l in g.splitlines() if re.fullmatch(r"[A-Za-z0-9+/=]{40,}", l.strip())))
        if b: open("%s%d.jpg" % (pre, i), "wb").write(base64.b64decode(b)); print("wrote", i)
        time.sleep(0.4)
    print(iqcap.run(p4, "decode", 5).strip()[:400])
finally:
    time.sleep(16)
    print(tx.read(4096).decode(errors="replace").strip()[-200:])
    txc("wifiscwout -e 0 -c 165")
    print(iqcap.run(p4, "decode on 5769", 30).strip()[-120:])
