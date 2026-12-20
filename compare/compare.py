"""Compares two run_cases.sh result trees (e.g. Linux v7 vs official Windows) without DirectXTex.
Usage: python3 -I compare.py <results A> <results B> [label A] [label B]  -> prints a Markdown report."""
import csv, hashlib, struct, sys, pathlib
import numpy as np
from PIL import Image
try:
    import texture2ddecoder as t2d
except ImportError:
    t2d = None

A, B = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
la = sys.argv[3] if len(sys.argv) > 3 else "A"; lb = sys.argv[4] if len(sys.argv) > 4 else "B"
def tsv(p):
    r = {}
    for row in csv.DictReader(open(p / "results.tsv"), delimiter="\t"):
        r[(row["case"], row["step"])] = row
    return r
ra, rb = tsv(A), tsv(B)
md5 = lambda p: hashlib.md5(p.read_bytes()).hexdigest()[:8] if p.exists() else "-"
BC = {71: ("bc1", 8), 72: ("bc1", 8), 77: ("bc3", 16), 78: ("bc3", 16), 80: ("bc4", 8), 83: ("bc5", 16),
      95: ("bc6", 16), 98: ("bc7", 16), 99: ("bc7", 16)}
def dds_info(p):
    b = p.read_bytes(); h, w, mips = struct.unpack_from("<III", b, 12)[0], struct.unpack_from("<I", b, 16)[0], struct.unpack_from("<I", b, 28)[0]
    fourcc = b[84:88]; off = 128; dxgi = None
    if fourcc == b"DX10": dxgi = struct.unpack_from("<I", b, 128)[0]; off = 148
    return dict(w=w, h=h, mips=mips, fourcc=fourcc, dxgi=dxgi, off=off, data=b[off:])
def decode_mip0(i):
    d = i["dxgi"]; w, h = i["w"], i["h"]
    if d in BC and t2d:
        kind, blk = BC[d]; n = max(1, w // 4) * max(1, h // 4) * blk
        fn = {"bc1": t2d.decode_bc1, "bc3": t2d.decode_bc3, "bc4": t2d.decode_bc4, "bc5": t2d.decode_bc5, "bc7": t2d.decode_bc7,
              "bc6": lambda x, w, h: t2d.decode_bc6(x, w, h, False)}[kind]
        return np.frombuffer(fn(i["data"][:n], w, h), np.uint8).reshape(h, w, 4).astype(int)
    return None
cases = sorted({c for c, s in ra} | {c for c, s in rb})
print(f"| case | step | exit {la} | exit {lb} | s {la} | s {lb} | result |\n|---|---|---|---|---|---|---|")
for c in cases:
    for s in ["import", "export_png", "export_tga", "export_dds"]:
        xa, xb = ra.get((c, s)), rb.get((c, s))
        if not xa and not xb: continue
        res = ""
        if s == "import":
            fa = next(iter((A / "import" / c).glob("*.xbm")), None); fb = next(iter((B / "import" / c).glob("*.xbm")), None)
            res = f"xbm md5 {md5(fa) if fa else '-'} / {md5(fb) if fb else '-'}" + (" identical" if fa and fb and md5(fa) == md5(fb) else "")
        else:
            e = s.split("_")[1]
            ga = [p for p in (A / "export" / c / e).glob(f"*.{e}")] if (A / "export" / c / e).exists() else []
            gb = [p for p in (B / "export" / c / e).glob(f"*.{e}")] if (B / "export" / c / e).exists() else []
            if not ga or not gb:
                res = f"files {len(ga)} / {len(gb)}"
            elif e in ("png", "tga"):
                ia, ib = Image.open(ga[0]), Image.open(gb[0])
                aa, ab = np.asarray(ia.convert("RGBA")).astype(int), np.asarray(ib.convert("RGBA")).astype(int)
                if aa.shape != ab.shape: res = f"size {ia.size}/{ib.size} mode {ia.mode}/{ib.mode}"
                else:
                    dif = np.abs(aa - ab); res = f"{ia.mode}/{ib.mode} {ia.size}, max diff {dif.max()}, mean {dif.mean():.3f}" + (" (bytes identical)" if md5(ga[0]) == md5(gb[0]) else "")
            else:
                da, db = dds_info(ga[0]), dds_info(gb[0])
                res = f"DXGI {da['dxgi']}/{db['dxgi']} fourcc {da['fourcc']}/{db['fourcc']} mips {da['mips']}/{db['mips']} {da['w']}x{da['h']}/{db['w']}x{db['h']}"
                if da["data"] == db["data"]: res += ", data identical"
                else:
                    ma, mb = decode_mip0(da), decode_mip0(db)
                    if ma is not None and mb is not None and ma.shape == mb.shape:
                        dif = np.abs(ma - mb); res += f", mip0 decoded max diff {dif.max()} mean {dif.mean():.3f}"
                    else: res += f", data differ ({len(da['data'])}/{len(db['data'])} bytes)"
        g = lambda x, k: x[k] if x else "-"
        print(f"| {c} | {s} | {g(xa,'exit')} | {g(xb,'exit')} | {g(xa,'seconds')} | {g(xb,'seconds')} | {res} |")
