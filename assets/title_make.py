# PicoTube's title film: title_photo.jpg (Pexels, free to use), a quick blink, a
# cheerful smile, a fast fade to the app. Each eye's opening: its upper and lower lid
# lines (measured on the photo); the blink and the smile move them with a vertical
# warp of the skin around. Frames into f/, 25 a second.
#   python3 title_make.py PHOTO OUTDIR
import numpy as np, os, sys
from PIL import Image, ImageEnhance
photo = sys.argv[1] if len(sys.argv) > 1 else 'title_photo.jpg'
outd = sys.argv[2] if len(sys.argv) > 2 else 'f'
im0 = Image.open(photo).convert('RGB')
im0 = ImageEnhance.Contrast(ImageEnhance.Color(im0).enhance(1.35)).enhance(1.15)                   # (warmer, brighter: cheerful)
src = np.asarray(im0).astype(np.float32) / 255
src = src ** 0.6
src[..., 0] *= 1.07; src[..., 2] *= 0.95
src = np.clip(src * 255, 0, 255)
H, W, _ = src.shape
EYES = [
    ([(513, 712), (566, 692), (614, 693), (686, 698), (739, 715), (782, 744), (844, 802)],
     [(513, 712), (566, 754), (614, 797), (686, 811), (739, 806), (796, 802), (844, 802)]),
    ([(1523, 804), (1624, 739), (1696, 710), (1804, 703), (1912, 717), (1998, 742), (2099, 775)],
     [(1523, 804), (1624, 800), (1732, 813), (1840, 813), (1948, 800), (2042, 786), (2099, 775)]),
]
UP, DN = 64, 80            # (the skin above the lid that stretches; below)

def frame(close, smile):
    out = src.copy()
    ys = np.arange(H, dtype=np.float32)
    for up, lo_pts in EYES:
        for x in range(up[0][0] + 1, up[-1][0]):
            U = np.interp(x, [p[0] for p in up], [p[1] for p in up])
            L = np.interp(x, [p[0] for p in lo_pts], [p[1] for p in lo_pts])
            if L - U < 1: continue
            lo = L - (L - U) * (0.07 * close + 0.40 * smile)        # the lower lid up (the smile)
            E = U + (lo - U) * min(1.0, close + 0.10 * smile)       # the upper lid down (the blink)
            sy = ys.copy()
            a = (ys >= U - UP) & (ys <= E)
            sy[a] = U - UP + (ys[a] - (U - UP)) * UP / (E - U + UP)
            b = (ys > E) & (ys >= lo) & (ys <= L + DN)
            sy[b] = L + (ys[b] - lo) * DN / (L + DN - lo)
            y0 = np.clip(np.floor(sy).astype(int), 0, H - 1); f = (sy - y0)[:, None]
            y1 = np.clip(y0 + 1, 0, H - 1)
            col = src[y0, x] * (1 - f) + src[y1, x] * f
            if close > 0.05:
                d = np.abs(ys - E)
                col *= (1 - 0.3 * close * np.clip(1 - d / 5, 0, 1))[:, None]
            out[:, x] = col
    return out

def ease(t): t = min(max(t, 0), 1); return t * t * (3 - 2 * t)

keys = []                                                            # (close, smile, fade)
keys += [(0, 0, 0)] * 14                                             # a look
keys += [(c, 0, 0) for c in (0.55, 1, 1, 0.6, 0.25)]                 # a quick blink
keys += [(0, 0, 0)] * 3
keys += [(0, ease(i / 7), 0) for i in range(8)]                      # the smile
keys += [(0, 1, 0)] * 16
keys += [(0, 1, ease(i / 5)) for i in range(6)]                      # a fast fade: on to the app
os.makedirs(outd, exist_ok=True)
n = len(keys)
for i, (c, s, fd) in enumerate(keys):
    im = frame(c, s)
    z = 1 + 0.04 * i / n                                              # (a slow push in)
    cw, chh = 1640 / z, 697 / z
    x0, y0 = 1306 - cw / 2, 762 - chh / 2
    img = Image.fromarray(np.clip(im, 0, 255).astype(np.uint8)).crop((int(x0), int(y0), int(x0 + cw), int(y0 + chh)))
    img = img.resize((1280, 544), Image.LANCZOS)
    if fd: img = Image.fromarray((np.asarray(img).astype(np.float32) * (1 - fd)).astype(np.uint8))
    img.save('%s/%04d.png' % (outd, i))
print(n, 'frames')
