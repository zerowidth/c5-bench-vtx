"""Render the tile scene to a GIF straight from its tile definitions (tools/scene_render.c), the picture the C5 sets out
to send. Run from the repo root after changing the scene; needs a C compiler and pillow.
usage: scene_gif.py [out.gif=docs/scene.gif] [frames=150] [step=2]   (every step-th scene frame, played at 30/step fps)"""
import os, subprocess, sys, tempfile
from PIL import Image

out = sys.argv[1] if len(sys.argv) > 1 else "docs/scene.gif"
frames = int(sys.argv[2]) if len(sys.argv) > 2 else 150
step = int(sys.argv[3]) if len(sys.argv) > 3 else 2
W, H = 31 * 24, 240

exe = os.path.join(tempfile.mkdtemp(), "scene_render")
subprocess.run(["cc", "-O2", "-Imain", "-o", exe, "tools/scene_render.c", "-lm"], check=True)
raw = subprocess.run([exe, str(frames), str(step)], check=True, capture_output=True).stdout
# 744 samples by 240 lines at 4:3 is 640 by 480 square pixels
ims = [Image.frombytes("RGB", (W, H), raw[k * W * H * 3:(k + 1) * W * H * 3]).resize((640, 480), Image.NEAREST)
       for k in range(frames)]
pal = ims[len(ims) // 2].quantize(colors=64, method=Image.Quantize.MEDIANCUT)
q = [im.quantize(palette=pal, dither=Image.Dither.NONE) for im in ims]
q[0].save(out, save_all=True, append_images=q[1:], duration=1000 * step // 30, loop=0, optimize=True)
print("%s: %d frames, %d KB" % (out, len(q), os.path.getsize(out) // 1024))
