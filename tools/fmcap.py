"""Start CW on the test C5, tune the P4 to it with fixed gain, fire a console command on the C5 and capture I/Q during it.
usage: fmcap.py OUT GAIN BACKOFF 'tx command' [delay_s] [samples]"""
import os, sys, time, importlib.util, serial
spec = importlib.util.spec_from_file_location("iqcap", os.environ.get("IQCAP") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../C5VRX/p4usb/tools/iqcap.py"))
iqcap = importlib.util.module_from_spec(spec); spec.loader.exec_module(iqcap)
out, gain, backoff, cmd = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
delay = float(sys.argv[5]) if len(sys.argv) > 5 else 0.05
n = int(sys.argv[6]) if len(sys.argv) > 6 else 1000000
tx = serial.Serial(os.environ.get("PORT") or sys.exit("set PORT to the C5's serial port"), 115200, timeout=0.2)
def txc(c, wait=0.15):
    tx.write(c.encode() + b"\r\n"); time.sleep(wait); return tx.read(4096).decode(errors="replace")
p4 = iqcap.open_console(iqcap.find_port(os.environ.get("P4_PORT")))
iqcap.run(p4, "", 3)
prev = iqcap.run(p4, "channel", 3).strip().splitlines()[-2:]
try:
    txc("wifiscwout -e 1 -c 165 -p %d" % backoff)
    iqcap.run(p4, "iq start 5825 2", 120)
    iqcap.run(p4, "c5 send gain %d" % gain, 5)
    iqcap.run(p4, "iq 8", 10)  # warm up
    tx.write(cmd.encode() + b"\r\n")
    time.sleep(delay)
    st = iqcap.run(p4, "iq %d" % n, 10)
    raw, _ = iqcap.download(p4)
    open(out, "wb").write(raw)
    time.sleep(0.3); print(tx.read(4096).decode(errors="replace").strip())
finally:
    txc("wifiscwout -e 0 -c 165")
    print("prev channel:", prev)
