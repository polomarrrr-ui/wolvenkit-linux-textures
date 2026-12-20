"""Writes the synthetic test textures (no game files) used on both Linux and Windows.
Usage: python3 -I make_synthetic.py <out dir>"""
import struct, sys, pathlib
import numpy as np
from PIL import Image

out = pathlib.Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
W, H = 256, 128
y, x = np.mgrid[0:H, 0:W]
ref = np.zeros((H, W, 4), np.uint8)
ref[..., 0] = x * 255 // (W - 1); ref[..., 1] = y * 255 // (H - 1)
ref[..., 2] = ((x // 8 + y // 8) % 2) * 255; ref[..., 3] = 255 - (x + y) * 255 // (W + H - 2)
im = Image.fromarray(ref, "RGBA")
im.save(out / "grad.png")
im.save(out / "grad.tga")
im.save(out / "grad.tiff")
im.convert("RGB").save(out / "grad.bmp")
im.convert("RGB").save(out / "grad.jpg", quality=95)
# normal-map-like texture (RG used, B = 255) for BC5
n = ref.copy(); n[..., 2] = 255; n[..., 3] = 255
Image.fromarray(n, "RGBA").save(out / "gradnormal_n.png")
# 1024x1024 noise + gradient for timing (BC7 / BC6H)
rng = np.random.default_rng(2077)
big = np.zeros((1024, 1024, 4), np.uint8)
yy, xx = np.mgrid[0:1024, 0:1024]
big[..., 0] = xx // 4; big[..., 1] = yy // 4; big[..., 2] = rng.integers(0, 256, (1024, 1024)); big[..., 3] = 255
Image.fromarray(big, "RGBA").save(out / "big1k.png")
# uncompressed DDS (legacy header, A8R8G8B8 = BGRA in memory), no mips
hdr = struct.pack("<4sIIIIIII44sIIIIIIIIIIIII", b"DDS ", 124, 0x1007 | 0x8, H, W, W * 4, 0, 1, b"\0" * 44,
                  32, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000, 0x1000, 0, 0, 0, 0)
(out / "grad.dds").write_bytes(hdr + ref[..., [2, 1, 0, 3]].tobytes())
print("synthetic inputs in", out)
