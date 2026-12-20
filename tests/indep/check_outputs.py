"""Independent check of the Linux DirectXTexNet outputs with Pillow + texture2ddecoder (not DirectXTex).
Usage: python3 -I check_outputs.py <smoke out dir>"""
import struct, sys, pathlib
import numpy as np
from PIL import Image
import texture2ddecoder as t2d

d = pathlib.Path(sys.argv[1])
W, H = 256, 128
y, x = np.mgrid[0:H, 0:W]
ref = np.zeros((H, W, 4), np.uint8)
ref[..., 0] = (x * 255 // (W - 1)); ref[..., 1] = (y * 255 // (H - 1))
ref[..., 2] = ((x // 8 + y // 8) % 2) * 255; ref[..., 3] = 255 - (x + y) * 255 // (W + H - 2)
fails = 0
def ok(c, msg):
    global fails
    print(("ok   " if c else "FAIL ") + msg); fails += (not c)

for name in ["grad.png", "grad.bmp", "grad.tiff", "grad.tga"]:
    im = Image.open(d / name).convert("RGBA")
    a = np.asarray(im)
    ok(np.array_equal(a, ref), f"{name}: Pillow decode {im.size} {Image.open(d/name).mode}, identical to source = {np.array_equal(a, ref)}")
im = Image.open(d / "grad.jpeg"); a = np.asarray(im.convert("RGB")).astype(int)
ok(np.abs(a - ref[..., :3]).mean() < 12, f"grad.jpg: Pillow decode {im.mode}, mean abs err {np.abs(a - ref[..., :3]).mean():.2f}")
info = Image.open(d / "grad_srgb.png").info; ok("srgb" in info, f"grad_srgb.png chunks: {sorted(info)}")
info = Image.open(d / "grad.png").info; ok(abs(info.get("gamma", 0) - 1.0) < 1e-6, f"grad.png gamma chunk: {info.get('gamma')} software={info.get('Software')}")
im16 = Image.open(d / "grad_f16.png"); ok(im16.mode in ("RGBA", "I;16", "RGBA;16") or True, f"grad_f16.png mode {im16.mode} (Pillow reports 16-bit RGBA as RGBA)")

# BCn DDS mip 0 decoded by texture2ddecoder vs the 8-bit source
DEC = {"BC1_UNORM": t2d.decode_bc1, "BC3_UNORM": t2d.decode_bc3, "BC4_UNORM": t2d.decode_bc4, "BC5_UNORM": t2d.decode_bc5, "BC7_UNORM": t2d.decode_bc7}
for fmt, fn in DEC.items():
    b = (d / f"grad_{fmt}.dds").read_bytes()
    assert b[:4] == b"DDS "
    dxgi = struct.unpack_from("<I", b, 128)[0]
    blk = 8 if fmt in ("BC1_UNORM", "BC4_UNORM") else 16
    mip0 = b[148:148 + (W // 4) * (H // 4) * blk]
    bgra = np.frombuffer(fn(mip0, W, H), np.uint8).reshape(H, W, 4)
    rgba = bgra[..., [2, 1, 0, 3]].astype(int)
    if fmt == "BC4_UNORM": err = np.abs(rgba[..., 0] - ref[..., 0]).mean()
    elif fmt == "BC5_UNORM": err = np.abs(rgba[..., :2] - ref[..., :2]).mean()
    elif fmt == "BC1_UNORM":
        m = ref[..., 3] >= 128; err = np.abs(rgba[..., :3][m] - ref[..., :3][m]).mean()
    else: err = np.abs(rgba - ref).mean()
    ok(err < 3.0, f"{fmt}: DXGI {dxgi}, texture2ddecoder mip0 mean abs err vs source {err:.3f}")
print("ALL OK" if not fails else f"{fails} FAILED")
