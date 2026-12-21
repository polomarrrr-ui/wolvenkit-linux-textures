"""Compare the wrapper's xbm with WolvenKit's own import of the same image (unpatched code path, option off):
same xbm settings (JSON without the texture data), same orientation, close pixels (both exported back to DDS).
usage: compare_wrapper.py <CLI> <image> <wrapper out root> <work dir>"""
import json, os, re, shutil, subprocess, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
CLI, IMG, WOUT, WORK = sys.argv[1:5]
os.makedirs(WORK, exist_ok=True)
CASES = [('TCM_QualityColor', 'TRF_TrueColor', 'true'), ('TCM_DXTNoAlpha', 'TRF_TrueColor', 'false'), ('TCM_DXTAlpha', 'TRF_TrueColor', 'false'),
         ('TCM_QualityR', 'TRF_Grayscale', 'false'), ('TCM_Normalmap', 'TRF_TrueColor', 'false'), ('TCM_HalfHDR_Unsigned', 'TRF_HDRFloat', 'false')]
def sh(cmd, env=None):
    p = subprocess.run(cmd, capture_output=True, text=True, env=dict(os.environ, **(env or {})))
    assert p.returncode == 0, p.stdout + p.stderr
def to_json(xbm):
    d = os.path.join(WORK, 'json', os.path.basename(os.path.dirname(xbm))); os.makedirs(d, exist_ok=True)
    shutil.copy(xbm, d); sh([CLI, 'convert', 'serialize', os.path.join(d, os.path.basename(xbm)), '-o', d])
    j = json.load(open([os.path.join(d, f) for f in os.listdir(d) if f.endswith('.json')][0]))
    s = json.dumps(j, sort_keys=True)
    s = re.sub(r'"Bytes": *"[^"]*"', '"Bytes": "<data>"', s)
    s = re.sub(r'"ExportedDateTime": *"[^"]*"', '"ExportedDateTime": ""', s)
    j = json.loads(s)
    return json.dumps(j, sort_keys=True), j
def export_dds(xbm, tag):
    d = os.path.join(WORK, 'exp', tag); shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    shutil.copy(xbm, d); sh([CLI, 'export', os.path.join(d, os.path.basename(xbm)), '-o', d, '--uext', 'dds'], {'MeshExportArgs__withMaterials': 'false'})
    f = [os.path.join(d, x) for x in os.listdir(d) if x.endswith('.dds')][0]
    b = open(f, 'rb').read(); h, w = np.frombuffer(b[12:20], np.uint32); fmt = int(np.frombuffer(b[128:132], np.uint32)[0])
    bpp = {28: 4, 29: 4, 61: 1, 49: 2, 2: 16, 10: 8}[fmt]; dt = {2: np.float32, 10: np.float16}.get(fmt, np.uint8)
    ch = bpp // np.dtype(dt).itemsize
    return np.frombuffer(b[148:148 + int(w) * int(h) * bpp], dt).reshape(int(h), int(w), ch).astype(np.float64)
ok_all = True
for comp, raw, gamma in CASES:
    mine = os.path.join(WOUT, comp, os.path.splitext(os.path.basename(IMG))[0] + '.xbm')
    ref_dir = os.path.join(WORK, 'normal', comp); os.makedirs(ref_dir, exist_ok=True); shutil.copy(IMG, ref_dir)
    env = {'XbmImportArgs__Compression': comp, 'XbmImportArgs__RawFormat': raw, 'XbmImportArgs__IsGamma': gamma}
    sh([CLI, 'import', os.path.join(ref_dir, os.path.basename(IMG)), '-o', ref_dir], env)
    ref = os.path.join(ref_dir, os.path.splitext(os.path.basename(IMG))[0] + '.xbm')
    js_m, jm = to_json(mine); js_r, jr = to_json(ref)
    same_settings = js_m == js_r
    a, b = export_dds(mine, comp + '_wrapper'), export_dds(ref, comp + '_normal')
    d = np.abs(a - b); flipped = np.abs(a[::-1] - b)
    upright = d.mean() < flipped.mean() / 4
    # pixels: BC7 comes from another encoder (bc7enc_rdo) so it may differ a little; every other format uses
    # WolvenKit's own encoder (DirectXTex) on the same converted image and must match (8-bit: within 1, float: 1e-3)
    if comp == 'TCM_QualityColor':
        close = d.mean() <= 1.0 and d.max() <= 16
    else:
        close = d.max() <= (1e-3 if comp.startswith('TCM_Half') else 1)
    print(f'{comp}: same xbm settings {same_settings}, mean |wrapper-normal| {d.mean():.4f}, max {d.max():.3f}, '
          f'(vs upside-down {flipped.mean():.4f}) orientation ok {upright}, pixels close {close}')
    if not same_settings:
        import difflib
        print('\n'.join(list(difflib.unified_diff(json.dumps(jr, indent=1, sort_keys=True).splitlines(), json.dumps(jm, indent=1, sort_keys=True).splitlines(), lineterm='', n=0))[:40]))
    ok_all &= bool(upright and same_settings and close)
# (the CI step looks for this exact line)
print('ORIENTATION ALL OK' if ok_all else 'ORIENTATION FAIL (orientation, xbm settings or pixels)')
