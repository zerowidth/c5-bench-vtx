"""Render the tile scene to a GIF with no radio in the loop: dump each frame's NCO words with scene_dump, simulate the
C5's FM output and decode it with txsim. Run from the repo root; needs a C compiler, numpy, scipy and pillow.
usage: scene_gif.py [out.gif=docs/scene.gif] [frames=150] [step=2]   (every step-th scene frame, played at 30/step fps)"""
import os, subprocess, sys, tempfile
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
import txsim

out = sys.argv[1] if len(sys.argv) > 1 else "docs/scene.gif"
frames = int(sys.argv[2]) if len(sys.argv) > 2 else 150
step = int(sys.argv[3]) if len(sys.argv) > 3 else 2
FIRST, ACTIVE = 11, 240   # decoded lines start at line 10 (the first hsync); active video at 21

tmp = tempfile.mkdtemp()
exe = os.path.join(tmp, "scene_dump")
subprocess.run(["cc", "-O2", "-Imain", "-o", exe, "tools/scene_dump.c", "-lm"], check=True)
ims = []
for i in range(frames):
    fi = i * step
    subprocess.run([exe, "frame.bin", str(fi)], cwd=tmp, check=True, capture_output=True)
    off = np.loadtxt(os.path.join(tmp, "off.txt"))
    z = txsim.simulate(os.path.join(tmp, "frame.bin"), off, 0, 600, off[-1])
    img, _ = txsim.decode_lines(txsim.fm(z), quiet=True)
    ims.append(Image.fromarray(img[FIRST:FIRST + ACTIVE]).resize((640, 480), Image.BILINEAR))
    print("\rframe %d/%d" % (i + 1, frames), end="", flush=True)
pal = ims[len(ims) // 2].quantize(colors=128, method=Image.Quantize.MEDIANCUT)
q = [im.quantize(palette=pal, dither=Image.Dither.NONE) for im in ims]
q[0].save(out, save_all=True, append_images=q[1:], duration=1000 * step // 30, loop=0, optimize=True)
print("\n%s: %d frames, %d KB" % (out, len(q), os.path.getsize(out) // 1024))
