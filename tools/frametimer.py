"""Measure a receiver's latency, dropped frames and tearing from the tile scene (tx on, tx marks on).
Reads the frame counter strips and the tear bar from each received frame; with --c5, times each frame's start from the
C5's serial marks and reports how long after it the frame arrived from the receiver.
usage: frametimer.py --video 'P4USB' [--c5 /dev/cu.usbmodem22101] [--seconds 10]   (live: ffmpeg avfoundation capture)
       frametimer.py --images g0.png g1.png ...                                       (offline: counters and tears only)
Needs numpy and pillow, and ffmpeg for live capture."""
import argparse, subprocess, threading, time
import numpy as np

# Scene geometry, from main/tile_scene.h and the timing model in main/tile_gen.h.
LINES, Y_CNT0, Y_CNT1, CNT_H, TILES = 240, 40, 232, 8, 31
Y_BLK, BLK_H, BLK_PITCH, BLK_TILE = 129, 10, 12, 9
BANDS = [(0, 40), (48, 126), (166, 200), (200, 232)]  # row bands checked for the tear bar
HL, DW = 7626.06, 46.3
GLEN = (HL - DW) / 19
X0_US, W_US = 9.43, 52.65  # the receiver's picture window: P4USB shows 52.65 us from 9.43 us after the hsync edge


def tile_x(i, w):
    half, g = (0, i + 6) if i < 13 else (1, i - 13)
    t_us = (half * HL + (g + 0.5) * GLEN) / 240
    return int((t_us - X0_US) / W_US * w)


def row_y(line, h):
    return int((line + 0.5) / LINES * h)


def read_digit(img, y0, y1):
    """The lit square in a row of ten, or None if no square stands out."""
    h, w = img.shape
    rows = img[row_y(y0, h):row_y(y1 - 1, h) + 1]
    v = np.array([rows[:, tile_x(BLK_TILE + i, w) - 3:tile_x(BLK_TILE + i, w) + 4].mean() for i in range(10)])
    o = np.sort(v)
    return int(np.argmax(v)) if o[-1] - o[-2] > 40 else None


def read_counter(img):
    d = [read_digit(img, Y_BLK + k * BLK_PITCH + 2, Y_BLK + k * BLK_PITCH + BLK_H - 2) for k in range(3)]
    return None if None in d else 100 * d[0] + 10 * d[1] + d[2]


def bar_tiles(img):
    """The brightest tile in each band, where the tear bar should be."""
    h, w = img.shape
    xs = [tile_x(i, w) for i in range(TILES)]
    out = []
    for a, b in BANDS:
        rows = img[row_y(a + 2, h):row_y(b - 2, h)]
        out.append(int(np.argmax([rows[:, x - 3:x + 4].mean() for x in xs])))
    return out


def analyse(img):
    n = read_counter(img)
    top, bot = read_digit(img, Y_CNT0 + 2, Y_CNT0 + CNT_H - 2), read_digit(img, Y_CNT1 + 2, Y_CNT1 + CNT_H - 2)
    tiles = bar_tiles(img)
    want = None if n is None else n % TILES
    torn = n is None or top != n % 10 or bot != n % 10 or any(t != want for t in tiles if t != TILES - 1)
    return n, top, bot, tiles, torn


def frames_live(device, seconds, size=(720, 480)):
    w, h = size
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-fflags", "nobuffer", "-f", "avfoundation", "-framerate", "30",
           "-video_size", "%dx%d" % size, "-i", device, "-t", str(seconds), "-f", "rawvideo", "-pix_fmt", "gray", "-"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    while True:
        buf = p.stdout.read(w * h)
        if len(buf) < w * h: break
        yield time.time(), np.frombuffer(buf, np.uint8).reshape(h, w).astype(float)


def read_marks(port, marks, stop):
    import serial
    s = serial.Serial(port, 115200, timeout=0.1)
    s.write(b"tx marks on\r\n")
    buf = b""
    while not stop.is_set():
        buf += s.read(256)
        t = time.time()
        while b"\n" in buf:
            ln, buf = buf.split(b"\n", 1)
            ln = ln.strip()
            if len(ln) == 5 and ln[:1] == b"F": marks.append((int(ln[1:], 16), t))
    s.write(b"tx marks off\r\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--video"); ap.add_argument("--c5"); ap.add_argument("--seconds", type=float, default=10)
    ap.add_argument("--images", nargs="*")
    a = ap.parse_args()
    marks, stop = [], threading.Event()
    if a.c5:
        th = threading.Thread(target=read_marks, args=(a.c5, marks, stop)); th.start()
    if a.images:
        from PIL import Image
        src = ((0, np.asarray(Image.open(f).convert("L"), float)) for f in a.images)
    else:
        src = frames_live(a.video, a.seconds)
    got = []
    for t, img in src:
        n, top, bot, tiles, torn = analyse(img)
        got.append((t, n, torn))
        print("%s frame %4s top %4s bottom %4s bar %s%s" % ("%.3f" % t if t else "-", n, top, bot, tiles, "  TORN" if torn else ""))
    stop.set()
    seen = [g[1] for g in got if g[1] is not None and not g[2]]
    if len(seen) > 1:
        d = np.diff(seen) % 1000
        print("%d frames: %d torn, %d repeated, %d skipped (%d frames missing)" % (
            len(got), sum(g[2] for g in got), int((d == 0).sum()), int((d > 1).sum()), int(np.clip(d - 1, 0, None).sum())))
    if len(marks) > 10:
        n, ts = np.array(marks, float).T
        n = np.unwrap(n % 1000, period=1000)
        b, c = np.polyfit(n, ts, 1)  # a frame's mark time from its number, with the USB jitter averaged out
        # the counter wraps every 1000 frames, so take the frame number nearest the mark fit at arrival
        lat = []
        for t, k, torn in got:
            if k is None or torn: continue
            m = k + 1000 * np.round(((t - c) / b - k) / 1000)
            lat.append(t - (c + b * m))
        if lat:
            lat = np.array(lat) * 1000
            print("frame period %.3f ms; arrival after frame start: median %.1f ms, min %.1f, max %.1f" % (
                b * 1000, np.median(lat), lat.min(), lat.max()))


if __name__ == "__main__":
    main()
