"""Web control page for the C5 bench VTX: serves vtxweb.html and relays its commands to the C5's console.

usage: vtxweb.py [--listen PORT] [--serial DEVICE | --fake]
The serial port defaults to port.py's choice. --fake simulates a C5, for working on the page without a board."""
import argparse, json, math, os, re, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
PROMPT = "vtx> "


class Board:
    """The C5's console. Opens the port lazily and again after an unplug."""

    def __init__(self, device):
        self.device, self.ser, self.lock = device, None, threading.Lock()

    def _open(self):
        import serial
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = self.device, 115200, 0.05
        s.dtr = s.rts = False  # RTS high would reset the C5
        s.open()
        self.ser = s

    def run(self, cmd, timeout=3.0):
        with self.lock:
            try:
                if not self.ser: self._open()
                self.ser.reset_input_buffer()
                self.ser.write(cmd.encode() + b"\r")
                buf, end = "", time.time() + timeout
                while time.time() < end and not buf.endswith(PROMPT):
                    buf += self.ser.read(4096).decode(errors="replace")
            except OSError as e:
                if self.ser: self.ser.close()
                self.ser = None
                print("%s: %s" % (self.device, e), file=sys.stderr)
                raise ConnectionError("C5 not connected at %s" % self.device)
        if not buf.endswith(PROMPT): raise TimeoutError("no prompt from %s within %gs" % (self.device, timeout))
        # The C5 echoes the line, then answers and prompts again.
        out = buf[:-len(PROMPT)].replace("\r\n", "\n")
        return out.split("\n", 1)[1] if "\n" in out else ""


BANDS = {"A": [5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725], "B": [5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866],
         "E": [5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945], "F": [5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880],
         "R": [5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917], "L": [5362, 5399, 5436, 5473, 5510, 5547, 5584, 5621]}


class FakeBoard:
    """Answers tx and status the way the firmware does, with a chip that warms while broadcasting."""

    device = "fake C5"

    def __init__(self):
        self.on, self.mhz, self.backoff = True, 5658, 80
        self.t0 = self.on_since = time.time()
        self.temp, self.temp_at = 40.0, time.time()

    def _temp(self):
        now = time.time()
        target = 92 if self.on else 45
        self.temp = target + (self.temp - target) * math.exp(-(now - self.temp_at) / 40)
        self.temp_at = now
        return self.temp

    def status(self):
        dur = lambda s: "%dh%02dm" % (s // 3600, s // 60 % 60) if s >= 3600 else "%dm%02ds" % (s // 60, s % 60)
        now = time.time()
        names = "/".join("%s%d" % (b, i + 1) for b, f in BANDS.items() for i, m in enumerate(f) if m == self.mhz)
        ch = min([36, 40, 44, 48, 52, 56, 60, 64] + list(range(100, 145, 4)) + list(range(149, 178, 4)),
                 key=lambda c: abs(5000 + 5 * c - self.mhz))
        words = round((self.mhz - 5000 - 5 * ch) * 1000 / 154)
        frames = int((now - self.on_since) * 29.97)
        lines = ["broadcast  on for %s, %d frames, 0 late" % (dur(int(now - self.on_since)), frames) if self.on
                 else "broadcast  off",
                 "channel    %s%d MHz (Wi-Fi channel %d %+d NCO words)" % (names + ", " if names else "", self.mhz, ch, words),
                 "power      backoff %d, about %.1f mW" % (self.backoff, 10 ** ((18 - self.backoff / 4) / 10)),
                 "chip       %.0f C, up %s, 129 KB heap free" % (self._temp(), dur(int(now - self.t0))),
                 "board      MAC 10:BD:A3:00:00:00"]
        return "\n".join(lines) + "\n"

    def run(self, cmd, timeout=3.0):
        time.sleep(0.05)
        args = cmd.split()
        if not args: return ""
        if args[0] == "status": return self.status()
        if args[0] != "tx": return "Unrecognized command\n"
        args = args[1:]
        force = bool(args) and args[-1] == "force"
        if force: args.pop()
        on = self.on
        if args and args[0] in ("on", "off"): on = args.pop(0) == "on"
        mhz, backoff = self.mhz, self.backoff
        if args:
            a = args.pop(0).upper()
            if len(a) == 2 and a[0] in BANDS and a[1] in "12345678": mhz = BANDS[a[0]][int(a[1]) - 1]
            elif a.isdigit() and 5150 <= int(a) <= 5950: mhz = int(a)
            else: return "unknown or unreachable channel %s\n" % a
        if args:
            backoff = int(args.pop(0))
            if not 0 <= backoff <= 80: return "backoff is 0 to 80 (0.25 dB steps)\n"
            if backoff < 20 and not force: return "backoff under 20 overheats the C5; add 'force' to use it anyway\n"
        if on and not self.on: self.on_since = time.time()
        self.on, self.mhz, self.backoff = on, mhz, backoff
        return self.status()


def parse_status(text):
    """Pull the status block's fields out of a command's output, or None if it has none."""
    m = re.search(r"^broadcast  (on|off)", text, re.M)
    if not m: return None
    s = {"on": m.group(1) == "on"}
    pats = {"on_for": r"on for (\S+),", "frames": r"(\d+) frames", "late": r"(\d+) late",
            "names": r"^channel    ([A-Z0-9/]+), ", "mhz": r"(\d+) MHz", "backoff": r"backoff (\d+)",
            "mw": r"about ([\d.]+) mW", "temp": r"^chip       (-?\d+) C", "up": r"up (\S+),",
            "heap_kb": r"(\d+) KB heap", "mac": r"MAC (\S+)"}
    for k, p in pats.items():
        m = re.search(p, text, re.M)
        if m: s[k] = m.group(1)
    for k in ("frames", "late", "mhz", "backoff", "temp", "heap_kb"):
        if k in s: s[k] = int(s[k])
    if "mw" in s: s["mw"] = float(s["mw"])
    return s


class Handler(BaseHTTPRequestHandler):
    board = None

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, body, ctype="application/json"):
        data = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _command(self, cmd):
        try:
            # scene blocks the console for its duration, up to a minute
            out = self.board.run(cmd, timeout=65 if cmd.startswith("scene") else 3)
        except (ConnectionError, TimeoutError) as e:
            return self._send(503, {"error": str(e), "device": self.board.device})
        self._send(200, {"out": out, "status": parse_status(out), "device": self.board.device})

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            with open(os.path.join(HERE, "vtxweb.html"), "rb") as f:
                return self._send(200, f.read(), "text/html; charset=utf-8")
        if self.path == "/api/status": return self._command("status")
        self._send(404, {"error": "not found"})

    def do_POST(self):
        if self.path != "/api/cmd": return self._send(404, {"error": "not found"})
        try:
            cmd = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))))["cmd"]
        except (ValueError, KeyError, TypeError):
            return self._send(400, {"error": "expected {\"cmd\": \"...\"}"})
        if not isinstance(cmd, str) or len(cmd) > 60 or not cmd.isprintable():
            return self._send(400, {"error": "one short console line"})
        self._command(cmd.strip())


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--listen", type=int, default=8058, help="HTTP port on localhost (default 8058)")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--serial", help="the C5's serial device (default: port.py's choice)")
    g.add_argument("--fake", action="store_true", help="simulate a C5 instead of opening one")
    a = ap.parse_args()
    if a.fake:
        Handler.board = FakeBoard()
    else:
        sys.path.insert(0, HERE)
        import port
        device = a.serial or port.find()
        if not device: sys.exit(1)
        Handler.board = Board(device)
    srv = ThreadingHTTPServer(("127.0.0.1", a.listen), Handler)
    print("C5 bench VTX control (%s) at http://localhost:%d/" % (Handler.board.device, a.listen), flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
