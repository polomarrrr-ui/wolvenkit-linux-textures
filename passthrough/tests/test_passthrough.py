"""End-to-end test of WolvenKit patch 0011 (keep pre-compressed DDS) with synthetic textures only.
usage: python3 -I test_passthrough.py <patched CLI> <unpatched CLI> <ddsmake> <work dir>
Source DDS files come from two encoders: etcpak (independent of DirectXTex) and ddsmake (DirectXTex, needed for BC6H).
Checks every kept import by exporting the xbm back to an uncompressed DDS (WolvenKit decodes + flips back) and comparing
every mip level with an independent decode (texture2ddecoder) of the source DDS."""
import os, re, struct, subprocess, sys, time, shutil
import numpy as np, etcpak, texture2ddecoder as t2d

CLI, BASE, DDSMAKE, WORK = sys.argv[1:5]
shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
DX = dict(BC1_UNORM=71, BC1_UNORM_SRGB=72, BC3_UNORM=77, BC3_UNORM_SRGB=78, BC4_UNORM=80, BC5_UNORM=83, BC6H_UF16=95,
          BC7_UNORM=98, BC7_UNORM_SRGB=99, R8G8B8A8_UNORM=28, R8G8B8A8_UNORM_SRGB=29, R8_UNORM=61, R8G8_UNORM=49,
          R16G16B16A16_FLOAT=10, R32G32B32A32_FLOAT=2)
NAME = {v: k for k, v in DX.items()}
results = []

def make_image(w, h, seed=1):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w]
    img = np.zeros((h, w, 4), np.uint8)
    img[..., 0] = (x * 255 // max(1, w - 1))
    img[..., 1] = (y * 255 // max(1, h - 1))
    img[..., 2] = ((x // 8 + y // 8) % 2) * 200 + rng.integers(0, 40, (h, w))
    img[..., 3] = 128 + (np.sin(x / 7.0) * 60 + np.cos(y / 5.0) * 60).astype(np.int16)
    img[: max(1, h // 8), :, :3] = (255, 0, 0)          # red bar at the TOP: orientation marker
    return img

def mips(img):
    out = [img]
    while out[-1].shape[0] > 1 or out[-1].shape[1] > 1:
        a = out[-1].astype(np.uint32); h, w = a.shape[:2]
        if h > 1: a = (a[0::2] + a[1::2]) // 2
        if w > 1: a = (a[:, 0::2] + a[:, 1::2]) // 2
        out.append(a.astype(np.uint8))
    return out

def pad4(a):
    h, w = a.shape[:2]; H, W = max(4, (h + 3) // 4 * 4), max(4, (w + 3) // 4 * 4)
    return np.pad(a, ((0, H - h), (0, W - w), (0, 0)), mode='edge')

ENC = {'BC1': etcpak.compress_bc1, 'BC3': etcpak.compress_bc3, 'BC4': etcpak.compress_bc4, 'BC5': etcpak.compress_bc5, 'BC7': etcpak.compress_bc7}

# BC7 2-subset partition shapes 62 and 63 (no vertically flipped twin) and their subset-1 anchor pixels
SHAPES_NO_TWIN = {62: ([0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0], 2), 63: ([0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1], 15)}

def bc7_mode1_block(px, shape):
    """px: 16 x RGB (0-255). A valid mode-1 block (6-bit endpoints, shared p-bits 0, 3-bit indices) approximating px."""
    part, anchor1 = SHAPES_NO_TWIN[shape]
    ep = [[0] * 3 for _ in range(4)]; idx = [0] * 16
    for sub in (0, 1):
        pix = [i for i in range(16) if part[i] == sub]
        lo = [min(px[i][c] for i in pix) >> 2 for c in range(3)]; hi = [max(px[i][c] for i in pix) >> 2 for c in range(3)]
        q = lambda v: ((v << 1) << 1) | ((v << 1) >> 6)      # 6 bits + p-bit 0 -> 7 bits -> 8 bits
        e0 = [q(v) for v in lo]; e1 = [q(v) for v in hi]
        axis = [e1[c] - e0[c] for c in range(3)]; n2 = sum(x * x for x in axis) or 1
        for i in pix:
            t = sum((px[i][c] - e0[c]) * axis[c] for c in range(3)) / n2
            idx[i] = max(0, min(7, int(round(t * 7))))
        anchor = 0 if sub == 0 else anchor1
        if idx[anchor] >= 4:   # anchor index must have its top bit clear: swap the endpoints, invert the indices
            lo, hi = hi, lo
            for i in pix: idx[i] = 7 - idx[i]
        ep[2 * sub], ep[2 * sub + 1] = lo, hi
    bits = 0b10; pos = 2
    def put(v, n):
        nonlocal bits, pos
        bits |= (v & ((1 << n) - 1)) << pos; pos += n
    put(shape, 6)
    for c in range(3):
        for e in range(4): put(ep[e][c], 6)
    put(0, 1); put(0, 1)
    for i in range(16): put(idx[i], 2 if i in (0, anchor1) else 3)
    assert pos == 128
    return bits.to_bytes(16, 'little')

def bc7_no_twin_dds(path, img):
    data = []
    for m in mips(img):
        p = pad4(m); h, w = p.shape[:2]; out = bytearray()
        for by in range(0, h, 4):
            for bx in range(0, w, 4):
                blk = p[by:by + 4, bx:bx + 4, :3].reshape(16, 3).astype(int).tolist()
                out += bc7_mode1_block(blk, 62 + ((bx + by) // 4) % 2)
        data.append(bytes(out))
    write_dds(path, img.shape[1], img.shape[0], 98, data)

def write_dds(path, w, h, dxgi, levels, alpha_mode=0):
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | (0x20000 if len(levels) > 1 else 0)
    hdr = struct.pack('<4s7I44x', b'DDS ', 124, flags, h, w, len(levels[0]), 0, len(levels))
    pf = struct.pack('<2I4s5I', 32, 0x4, b'DX10', 0, 0, 0, 0, 0)
    caps = struct.pack('<4I4x', 0x1000 | (0x400008 if len(levels) > 1 else 0), 0, 0, 0)
    dx10 = struct.pack('<5I', dxgi, 3, 0, 1, alpha_mode)
    open(path, 'wb').write(hdr + pf + caps + dx10 + b''.join(levels))

def etcpak_dds(path, img, fmt, dxgi, nomips=False, levels=None):
    lv = [img] if nomips else mips(img)[:levels]
    data = [ENC[fmt](pad4(m).tobytes(), pad4(m).shape[1], pad4(m).shape[0]) for m in lv]
    write_dds(path, img.shape[1], img.shape[0], dxgi, data)

def read_dds(path):
    b = open(path, 'rb').read()
    h, w = struct.unpack_from('<2I', b, 12); nm = max(1, struct.unpack_from('<I', b, 28)[0])
    four = b[84:88]; off = 128; dxgi = None
    if four == b'DX10': dxgi = struct.unpack_from('<I', b, 128)[0]; off = 148
    levels = []
    for i in range(nm):
        lw, lh = max(1, w >> i), max(1, h >> i)
        name = NAME.get(dxgi, str(dxgi))
        if name.startswith(('BC1', 'BC4')): n = max(1, (lw + 3) // 4) * max(1, (lh + 3) // 4) * 8
        elif name.startswith('BC'): n = max(1, (lw + 3) // 4) * max(1, (lh + 3) // 4) * 16
        else: n = lw * lh * {28: 4, 29: 4, 61: 1, 49: 2, 10: 8, 2: 16}[dxgi]
        levels.append((lw, lh, b[off:off + n])); off += n
    return dxgi, levels

DEC = {'BC1': t2d.decode_bc1, 'BC3': t2d.decode_bc3, 'BC4': t2d.decode_bc4, 'BC5': t2d.decode_bc5, 'BC7': t2d.decode_bc7}

def decode_src(fmt, lw, lh, data):
    W, H = max(4, (lw + 3) // 4 * 4), max(4, (lh + 3) // 4 * 4)
    bgra = np.frombuffer(DEC[fmt](data, W, H), np.uint8).reshape(H, W, 4)[:lh, :lw]
    rgba = bgra[..., [2, 1, 0, 3]]
    return {'BC4': rgba[..., :1], 'BC5': rgba[..., :2]}.get(fmt, rgba)

def exported_rgba(dxgi, lw, lh, data):
    if dxgi in (28, 29): return np.frombuffer(data, np.uint8).reshape(lh, lw, 4)
    if dxgi == 61: return np.frombuffer(data, np.uint8).reshape(lh, lw, 1)
    if dxgi == 49: return np.frombuffer(data, np.uint8).reshape(lh, lw, 2)
    if dxgi == 10: return np.frombuffer(data, np.float16).reshape(lh, lw, 4)
    if dxgi == 2: return np.frombuffer(data, np.float32).reshape(lh, lw, 4)
    raise ValueError(dxgi)

def run(cli, src, env, outdir):
    os.makedirs(outdir, exist_ok=True); shutil.copy(src, outdir)
    e = dict(os.environ, **env)
    t0 = time.time()
    p = subprocess.run([cli, 'import', os.path.join(outdir, os.path.basename(src)), '-o', outdir], env=e, capture_output=True, text=True)
    dt = time.time() - t0
    xbm = os.path.join(outdir, os.path.splitext(os.path.basename(src))[0] + '.xbm')
    return p.returncode, p.stdout + p.stderr, xbm, dt

def export(cli, xbm, outdir):
    os.makedirs(outdir, exist_ok=True); shutil.copy(xbm, outdir)
    e = dict(os.environ, MeshExportArgs__withMaterials='false')
    p = subprocess.run([cli, 'export', os.path.join(outdir, os.path.basename(xbm)), '-o', outdir, '--uext', 'dds'], env=e, capture_output=True, text=True)
    dds = [f for f in os.listdir(outdir) if f.endswith('.dds')]
    assert p.returncode == 0 and dds, p.stdout + p.stderr
    return read_dds(os.path.join(outdir, dds[0]))

# mean |error| (0-255) allowed in BC7 blocks the flip had to re-encode with DirectXTex: any count / 50 blocks or more
# (local run 2026-12-21: 2 noisy blocks 4.3, 1034 smooth blocks 0.24; with rows reversed 12.0 / 6.3)
RE_MEAN_MAX, RE_MEAN_MAX_MANY = 8.0, 2.0

def check(name, src, fmt, comp, raw, gamma, expect, extra=None, flipped_src=False, min_reencoded=0):
    env = {'XbmImportArgs__Compression': comp, 'XbmImportArgs__RawFormat': raw, 'XbmImportArgs__IsGamma': gamma,
           'XbmImportArgs__KeepCompressedDds': 'true', **(extra or {})}
    rc, log, xbm, dt = run(CLI, src, env, f'{WORK}/{name}/import')
    msg = re.findall(r'"[^"]+": (?:kept|re-encoding|could not)[^\n]*', log)
    msg = msg[0] if msg else '(no passthrough message)'
    kept = 'kept the DDS blocks' in msg
    row = dict(case=name, exit=rc, kept=kept, expect=expect, msg=msg, seconds=round(dt, 1))
    ok = rc == 0 and os.path.exists(xbm) and kept == (expect == 'kept')
    if ok and kept and fmt != 'BC6H':
        dxgi, out = export(CLI, xbm, f'{WORK}/{name}/export')
        _, srcl = read_dds(src)
        assert len(out) == len(srcl), (len(out), len(srcl))
        m = re.search(r'(\d+) of (\d+) BC7 blocks re-encoded', msg); allowed = int(m.group(1)) if m else 0
        # reference 1: DirectXTex decode of the source (same decoder as the export): must match exactly
        ref = f'{WORK}/{name}/ref_decoded.dds'
        subprocess.run([DDSMAKE, src, ref, 'DECODE'], check=True, capture_output=True)
        rdx, refl = read_dds(ref)
        bad_blocks = 0; maxdiff = 0; indep_max = 0; re_err = []; re_err_wrong_rows = []
        for (lw, lh, d), (sw, sh, sd), (rw, rh, rd) in zip(out, srcl, refl):
            a = exported_rgba(dxgi, lw, lh, d).astype(int)
            r = exported_rgba(rdx, rw, rh, rd).astype(int)
            s = decode_src(fmt, sw, sh, sd).astype(int)   # reference 2: independent decoder (rounding may differ by 1)
            if flipped_src: r = r[::-1]; s = s[::-1]
            diff = np.abs(a - r).max(axis=-1)
            same = np.ones(diff.shape, bool)
            for by in range(0, lh, 4):
                for bx in range(0, lw, 4):
                    blk = diff[by:by + 4, bx:bx + 4]
                    if blk.max() > 0:
                        bad_blocks += 1; maxdiff = max(maxdiff, int(blk.max())); same[by:by + 4, bx:bx + 4] = False
                        # a re-encoded block: its error, and the error it would have with its rows in the wrong order
                        ra, rr = a[by:by + 4, bx:bx + 4], r[by:by + 4, bx:bx + 4]
                        re_err.append(np.abs(ra - rr).mean())
                        if rr.shape[0] > 1: re_err_wrong_rows.append(np.abs(ra[::-1] - rr).mean())
            if same.any(): indep_max = max(indep_max, int(np.abs(a - s).max(axis=-1)[same].max()))
        row['blocks_differing'] = bad_blocks; row['max_diff_in_them'] = maxdiff; row['max_diff_vs_independent_decoder'] = indep_max
        reenc_ok = True
        if re_err:
            row['reencoded_mean_err'] = round(float(np.mean(re_err)), 2)
            row['reencoded_mean_err_if_rows_reversed'] = round(float(np.mean(re_err_wrong_rows)), 2) if re_err_wrong_rows else None
            reenc_ok = np.mean(re_err) <= RE_MEAN_MAX
            if len(re_err) >= 50:   # enough blocks to tell the right row order from the wrong one
                reenc_ok = reenc_ok and np.mean(re_err) <= RE_MEAN_MAX_MANY and np.mean(re_err) < np.mean(re_err_wrong_rows) / 2
        ok = bool(ok and bad_blocks <= allowed and indep_max <= 1 and reenc_ok and allowed >= min_reencoded)
    if ok and kept and fmt == 'BC6H':
        dxgi, out = export(CLI, xbm, f'{WORK}/{name}/export')
        row['mips_exported'] = len(out)
        a = exported_rgba(dxgi, out[0][0], out[0][1], out[0][2]).astype(np.float32)
        row['top_rows_red'] = bool(a[:4, :, 0].mean() > 0.9 and a[:4, :, 1].mean() < 0.1)   # marker must be at the top
        ok = ok and row['top_rows_red']
    row['ok'] = ok
    results.append(row)
    print(('PASS ' if ok else 'FAIL ') + name, {k: v for k, v in row.items() if k not in ('case', 'ok')}, flush=True)
    return xbm

S = f'{WORK}/src'; os.makedirs(S)
img = make_image(256, 256); a_img = img.copy()
from PIL import Image
Image.fromarray(img).save(f'{S}/color.png')
for fmt, dxgi in [('BC1', 71), ('BC3', 77), ('BC4', 80), ('BC5', 83), ('BC7', 98)]:
    etcpak_dds(f'{S}/{fmt.lower()}_etcpak.dds', img, fmt, dxgi)
etcpak_dds(f'{S}/bc1srgb_etcpak.dds', img, 'BC1', 72)
etcpak_dds(f'{S}/bc7srgb_etcpak.dds', img, 'BC7', 99)
etcpak_dds(f'{S}/bc7_nomips_etcpak.dds', img, 'BC7', 98, nomips=True)
etcpak_dds(f'{S}/bc1_wide_etcpak.dds', make_image(256, 64, 2), 'BC1', 71)
etcpak_dds(f'{S}/bc1_h12_etcpak.dds', make_image(256, 12, 3), 'BC1', 71)
etcpak_dds(f'{S}/bc7_3levels_etcpak.dds', img, 'BC7', 98, levels=3)
bc7_no_twin_dds(f'{S}/bc7_no_twin.dds', make_image(128, 128, 4))
def dm(out, fmt, *flags):
    subprocess.run([DDSMAKE, f'{S}/color.png', f'{S}/{out}', fmt, *flags], check=True, capture_output=True)
dm('bc7_dxtex.dds', 'BC7_UNORM'); dm('bc7_dxtex_preflipped.dds', 'BC7_UNORM', '--flip')
dm('bc6h_preflipped.dds', 'BC6H_UF16', '--flip'); dm('bc6h.dds', 'BC6H_UF16')
dm('bc3_pm.dds', 'BC3_UNORM', '--pmalpha')

C, G, T = 'TRF_TrueColor', 'TRF_Grayscale', 'TRF_HDRFloat'
check('bc1', f'{S}/bc1_etcpak.dds', 'BC1', 'TCM_DXTNoAlpha', C, 'false', 'kept')
check('bc1_srgb_dds_linear_settings', f'{S}/bc1srgb_etcpak.dds', 'BC1', 'TCM_DXTNoAlpha', C, 'false', 'kept')
check('bc1_wide_256x64', f'{S}/bc1_wide_etcpak.dds', 'BC1', 'TCM_DXTNoAlpha', C, 'false', 'kept')
check('bc3_linear', f'{S}/bc3_etcpak.dds', 'BC3', 'TCM_DXTAlphaLinear', C, 'false', 'kept')
check('bc4', f'{S}/bc4_etcpak.dds', 'BC4', 'TCM_QualityR', G, 'false', 'kept')
check('bc5', f'{S}/bc5_etcpak.dds', 'BC5', 'TCM_Normalmap', C, 'false', 'kept')
check('bc7_etcpak', f'{S}/bc7_etcpak.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'kept')
check('bc7srgb_etcpak', f'{S}/bc7srgb_etcpak.dds', 'BC7', 'TCM_QualityColor', C, 'true', 'kept')
check('bc7_dxtex', f'{S}/bc7_dxtex.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'kept')
check('bc7_dxtex_preflipped', f'{S}/bc7_dxtex_preflipped.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'kept', {'XbmImportArgs__DdsIsFlipped': 'true'}, flipped_src=True)
check('bc7_nomips_genmips_off', f'{S}/bc7_nomips_etcpak.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'kept', {'XbmImportArgs__GenerateMipMaps': 'false'})
check('bc6h_preflipped', f'{S}/bc6h_preflipped.dds', 'BC6H', 'TCM_HalfHDR_Unsigned', T, 'false', 'kept', {'XbmImportArgs__DdsIsFlipped': 'true'})
check('bc3_dxtalpha_premultiplied_dds', f'{S}/bc3_pm.dds', 'BC3', 'TCM_DXTAlpha', C, 'false', 'kept')
check('bc7_partial_chain_genmips_off', f'{S}/bc7_3levels_etcpak.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'kept', {'XbmImportArgs__GenerateMipMaps': 'false'})
# every block uses a partition shape with no flipped twin: all of them go through the re-encode path
check('bc7_all_blocks_reencoded', f'{S}/bc7_no_twin.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'kept', min_reencoded=1000)
# fallbacks (normal import, with a message)
check('fallback_bc6h_not_preflipped', f'{S}/bc6h.dds', 'BC6H', 'TCM_HalfHDR_Unsigned', T, 'false', 'reencode')
check('fallback_bc1_dds_bc7_settings', f'{S}/bc1_etcpak.dds', 'BC1', 'TCM_QualityColor', C, 'false', 'reencode')
check('fallback_nomips_genmips_on', f'{S}/bc7_nomips_etcpak.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'reencode')
check('fallback_dxtalpha_not_pm', f'{S}/bc3_etcpak.dds', 'BC3', 'TCM_DXTAlpha', C, 'false', 'reencode')
check('fallback_height12_mip6', f'{S}/bc1_h12_etcpak.dds', 'BC1', 'TCM_DXTNoAlpha', C, 'false', 'reencode')
check('fallback_partial_chain_genmips_on', f'{S}/bc7_3levels_etcpak.dds', 'BC7', 'TCM_QualityColor', C, 'false', 'reencode')

# DdsIsFlipped also holds when the DDS can't be kept: the normal import must not flip it a second time
xbm = check('fallback_preflipped_dds_no_double_flip', f'{S}/bc7_dxtex_preflipped.dds', 'BC7', 'TCM_DXTNoAlpha', C, 'false', 'reencode', {'XbmImportArgs__DdsIsFlipped': 'true'})
_, o = export(CLI, xbm, f'{WORK}/fallback_preflipped_dds_no_double_flip/export')
top = exported_rgba(28, *o[0][:2], o[0][2])
# color.png: red bar (G=0) at the top, G = row gradient (near 255 at the bottom)
upright = bool(top[:8, :, 0].mean() > 200 and top[:8, :, 1].mean() < 20 and top[-8:, :, 1].mean() > 200)
results[-1]['upright'] = upright; results[-1]['ok'] = bool(results[-1]['ok'] and upright)
print(('PASS ' if upright else 'FAIL ') + 'fallback_preflipped_dds_no_double_flip orientation, upright:', upright, flush=True)

# option off: no passthrough, and the xbm is byte-identical to the unpatched build
for name, src, comp, raw in [('off_bc7_dds', f'{S}/bc7_etcpak.dds', 'TCM_QualityColor', C), ('off_bc1_dds', f'{S}/bc1_etcpak.dds', 'TCM_DXTNoAlpha', C),
                             ('off_png_bc1', f'{S}/color.png', 'TCM_DXTNoAlpha', C), ('off_png_none', f'{S}/color.png', 'TCM_None', C)]:
    env = {'XbmImportArgs__Compression': comp, 'XbmImportArgs__RawFormat': raw, 'XbmImportArgs__IsGamma': 'false'}
    r1 = run(CLI, src, env, f'{WORK}/{name}/patched'); r2 = run(BASE, src, env, f'{WORK}/{name}/base')
    same = r1[0] == 0 and r2[0] == 0 and open(r1[2], 'rb').read() == open(r2[2], 'rb').read()
    nomsg = 'kept the DDS' not in r1[1] and 're-encoding the DDS' not in r1[1]
    results.append(dict(case=name, ok=same and nomsg, identical_to_unpatched=same, seconds=round(r1[3], 1)))
    print(('PASS ' if same and nomsg else 'FAIL ') + name, 'identical to unpatched:', same, 'no passthrough message:', nomsg, flush=True)

# normal-path orientation reference: the same BC7 DDS re-encoded (option off) must give nearly the same export
env = {'XbmImportArgs__Compression': 'TCM_QualityColor', 'XbmImportArgs__RawFormat': C, 'XbmImportArgs__IsGamma': 'false'}
_, _, x_off, _ = run(CLI, f'{S}/bc7_etcpak.dds', env, f'{WORK}/orient/off')
_, o_off = export(CLI, x_off, f'{WORK}/orient/off_export')
_, o_keep = export(CLI, f'{WORK}/bc7_etcpak/import/bc7_etcpak.xbm', f'{WORK}/orient/keep_export')
d = np.abs(exported_rgba(28, *o_off[0][:2], o_off[0][2]).astype(int) - exported_rgba(28, *o_keep[0][:2], o_keep[0][2]).astype(int))
ok = d.mean() < 3
results.append(dict(case='orientation_vs_normal_import', ok=bool(ok), mean_abs_diff=round(float(d.mean()), 3), max_diff=int(d.max())))
print(('PASS ' if ok else 'FAIL ') + 'orientation_vs_normal_import', 'mean', round(float(d.mean()), 3), 'max', int(d.max()))

import json
json.dump(results, open(f'{WORK}/results.json', 'w'), indent=1)
fails = [r['case'] for r in results if not r['ok']]
print('ALL OK' if not fails else f'FAILED: {fails}')
sys.exit(1 if fails else 0)
