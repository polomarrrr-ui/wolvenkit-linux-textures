#!/usr/bin/env python3
"""wk-fast-texture-import: image -> xbm with a fast BC encoder, through WolvenKit's DDS passthrough (local patch 0011).

Steps: 1. ddsmake (DirectXTex, as WolvenKit) converts the image like WolvenKit's import would (FORCE_WIC: sRGB/linear keeps
values), flips it vertically, premultiplies alpha when the settings ask for it and makes the mip levels;
2. BC7: bc7enc_rdo compresses each level (about 100x faster than WolvenKit's CPU encoder on Linux, similar or better
   quality). BC1-BC5 and BC6H: DirectXTex, the encoder WolvenKit uses (BC1-BC5 are fast anyway; BC6H stays slow: no
   faster open encoder here). bc7enc_rdo's BC1 has no 1-bit alpha, so it is not used for BC1-BC5;
3. the levels go into one DX10 DDS (alpha mode premultiplied when it was premultiplied);
4. the patched WolvenKit CLI imports it with KeepCompressedDds=true and DdsIsFlipped=true, so the blocks are written as they are.
The script fails if WolvenKit did not keep the blocks (it would have re-encoded: slow, and not what was asked).

Example:
  wk-fast-texture-import.py body_d.png -o out/ --compression TCM_QualityColor --gamma
Standard library only. Tool paths: options, or env WK_CLI / WK_DDSMAKE / WK_BC7ENC.
"""
import argparse, os, shutil, struct, subprocess, sys, tempfile, time

# WolvenKit CommonFunctions.GetDXGIFormat (compressed cases): compression -> (DXGI linear, DXGI sRGB or None)
FORMATS = {
    'TCM_DXTNoAlpha':      (71, 72),    # BC1
    'TCM_DXTAlpha':        (77, 78),    # BC3, WolvenKit premultiplies alpha
    'TCM_DXTAlphaLinear':  (77, 78),    # BC3
    'TCM_Normalmap':       (83, None),  # BC5
    'TCM_QualityR':        (80, None),  # BC4
    'TCM_QualityRG':       (83, None),  # BC5
    'TCM_QualityColor':    (98, 99),    # BC7: bc7enc_rdo (fast)
    'TCM_HalfHDR_Unsigned': (95, None), # BC6H UF16
    'TCM_HalfHDR_Signed':  (96, None),  # BC6H SF16
}
DXGI_NAME = {71: 'BC1_UNORM', 72: 'BC1_UNORM_SRGB', 77: 'BC3_UNORM', 78: 'BC3_UNORM_SRGB', 80: 'BC4_UNORM', 83: 'BC5_UNORM',
             95: 'BC6H_UF16', 96: 'BC6H_SF16', 98: 'BC7_UNORM', 99: 'BC7_UNORM_SRGB'}

def tool(path, env, name):
    p = path or os.environ.get(env)
    if not p or not os.path.exists(p):
        sys.exit(f'{name} not found: give --{name.lower()} or set {env}')
    return os.path.abspath(p)

def run(cmd, **kw):
    p = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if p.returncode != 0:
        sys.exit(f'failed ({p.returncode}): {" ".join(cmd)}\n{p.stdout}\n{p.stderr}')
    return p.stdout + p.stderr

def dds_payload(path):
    b = open(path, 'rb').read()
    if b[:4] != b'DDS ':
        sys.exit(f'not a DDS: {path}')
    return b[148:] if b[84:88] == b'DX10' else b[128:]

def write_dds(path, w, h, dxgi, levels, premultiplied):
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | (0x20000 if len(levels) > 1 else 0) | 0x80000
    hdr = struct.pack('<4s7I44x', b'DDS ', 124, flags, h, w, len(levels[0]), 0, len(levels))
    pf = struct.pack('<2I4s5I', 32, 0x4, b'DX10', 0, 0, 0, 0, 0)
    caps = struct.pack('<4I4x', 0x1000 | (0x400008 if len(levels) > 1 else 0), 0, 0, 0)
    dx10 = struct.pack('<5I', dxgi, 3, 0, 1, 2 if premultiplied else 0)   # alpha mode 2 = premultiplied
    with open(path, 'wb') as f:
        f.write(hdr + pf + caps + dx10 + b''.join(levels))

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('image')
    ap.add_argument('-o', '--out', required=True, help='folder for the .xbm (named after the image)')
    ap.add_argument('--compression', required=True, choices=sorted(FORMATS))
    ap.add_argument('--rawformat', default='TRF_TrueColor', help='XbmImportArgs RawFormat (default TRF_TrueColor; TRF_HDRFloat for BC6H)')
    g = ap.add_mutually_exclusive_group()
    g.add_argument('--gamma', action='store_true', help='sRGB (IsGamma=true), for colour textures')
    g.add_argument('--linear', action='store_true', help='linear (IsGamma=false, the default)')
    ap.add_argument('--group', help='XbmImportArgs TextureGroup, e.g. TEXG_Generic_Normal')
    ap.add_argument('--premultiply', action='store_true', help='premultiply alpha (always on for TCM_DXTAlpha, as WolvenKit)')
    ap.add_argument('--no-mips', action='store_true', help='one level only (GenerateMipMaps=false)')
    ap.add_argument('--not-streamable', action='store_true', help='IsStreamable=false (UI, fonts, LUTs)')
    ap.add_argument('--keep-dds', help='also keep the intermediate DDS at this path')
    ap.add_argument('--cli'); ap.add_argument('--ddsmake'); ap.add_argument('--bc7enc')
    a = ap.parse_args()

    cli = tool(a.cli, 'WK_CLI', 'cli'); ddsmake = tool(a.ddsmake, 'WK_DDSMAKE', 'ddsmake')
    linear_fmt, srgb_fmt = FORMATS[a.compression]
    gamma = a.gamma
    if gamma and srgb_fmt is None:
        sys.exit(f'{a.compression} has no sRGB format: WolvenKit converts sRGB to linear while compressing then; '
                 'use its normal import for this combination')
    dxgi = srgb_fmt if gamma else linear_fmt
    premultiply = a.premultiply or a.compression == 'TCM_DXTAlpha'
    src = os.path.abspath(a.image)
    stem = os.path.splitext(os.path.basename(src))[0]
    out = os.path.abspath(a.out); os.makedirs(out, exist_ok=True)
    t0 = time.time()

    with tempfile.TemporaryDirectory(prefix='wkfast-') as tmp:
        dds = os.path.join(tmp, stem + '.dds')
        common = ['--flip'] + (['--pmalpha'] if premultiply else []) + (['--nomips'] if a.no_mips else [])
        if dxgi not in (98, 99):   # BC1-BC5, BC6H: DirectXTex (as WolvenKit), flipped and with mips here
            run([ddsmake, src, dds, DXGI_NAME[dxgi]] + common)
            encoder = 'DirectXTex'
        else:
            bc7enc = tool(a.bc7enc, 'WK_BC7ENC', 'bc7enc')
            prefix = os.path.join(tmp, 'level')
            run([ddsmake, src, prefix, 'LEVELS', DXGI_NAME[dxgi]] + common)
            files = sorted(f for f in os.listdir(tmp) if f.startswith('level_') and f.endswith('.png'))
            levels = []
            for f in files:
                lvl_dds = os.path.join(tmp, f[:-4] + '.dds')
                run([bc7enc, '-q', '-g', '-f', os.path.join(tmp, f), lvl_dds], cwd=tmp)
                levels.append(dds_payload(lvl_dds))
            # size of level 0 from its PNG header
            w, h = struct.unpack('>2I', open(os.path.join(tmp, files[0]), 'rb').read()[16:24])
            write_dds(dds, w, h, dxgi, levels, premultiply)
            encoder = 'bc7enc_rdo'
        t_enc = time.time() - t0

        env = dict(os.environ,
                   XbmImportArgs__Compression=a.compression, XbmImportArgs__RawFormat=a.rawformat,
                   XbmImportArgs__IsGamma='true' if gamma else 'false',
                   XbmImportArgs__KeepCompressedDds='true', XbmImportArgs__DdsIsFlipped='true',
                   XbmImportArgs__GenerateMipMaps='false' if a.no_mips else 'true',
                   XbmImportArgs__PremultiplyAlpha='true' if premultiply else 'false',
                   XbmImportArgs__IsStreamable='false' if a.not_streamable else 'true')
        if a.group:
            env['XbmImportArgs__TextureGroup'] = a.group
        # import into the temp folder first: the xbm only reaches the output folder when WolvenKit kept the blocks
        # (an import that fell back to re-encoding is slow, and not what was asked)
        imp = os.path.join(tmp, 'xbm'); os.makedirs(imp)
        log = run([cli, 'import', dds, '-o', imp], env=env)
        if a.keep_dds:
            shutil.copy(dds, a.keep_dds)
        made = os.path.join(imp, stem + '.xbm')
        kept = [l for l in log.splitlines() if 'kept the DDS blocks' in l]
        if not kept or not os.path.exists(made):
            sys.exit(f'WolvenKit did not keep the DDS blocks (is this the patched build?); nothing written to {out}:\n{log}')
        xbm = os.path.join(out, stem + '.xbm')
        shutil.move(made, xbm)
    print(f'{xbm}\n  {kept[0].strip()}\n  encoder {encoder}: {t_enc:.1f} s, total {time.time() - t0:.1f} s')

if __name__ == '__main__':
    main()
