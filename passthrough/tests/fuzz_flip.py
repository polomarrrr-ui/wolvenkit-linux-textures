"""Independent check of BcBlockFlip: decode(flip(blocks)) must equal the decoded image flipped vertically,
pixel for pixel, for every block the flip reports as done (texture2ddecoder = separate decoder implementation)."""
import os, random, subprocess, sys, tempfile
import numpy as np, texture2ddecoder as t2d

HARNESS = sys.argv[1]
BS = {'BC1': 8, 'BC2': 16, 'BC3': 16, 'BC4': 8, 'BC5': 16, 'BC7': 16}

def decode(fmt, data, w, h):
    W, H = max(4, (w + 3) // 4 * 4), max(4, (h + 3) // 4 * 4)
    if fmt == 'BC2':  # no BC2 in texture2ddecoder: alpha by hand + colour halves via BC1
        bx = W // 4; out = np.zeros((H, W, 2), np.int64)
        col = b''.join(data[i + 8:i + 16] for i in range(0, len(data), 16))
        c = np.frombuffer(t2d.decode_bc1(col, W, H), np.uint8).reshape(H, W, 4)
        for k in range(0, len(data), 16):
            by, bxx = divmod(k // 16, bx)
            for p in range(16):
                r, cc = divmod(p, 4)
                a = (int.from_bytes(data[k:k + 8], 'little') >> (4 * p)) & 15
                out[by * 4 + r, bxx * 4 + cc, 0] = a
        out[..., 1] = c[..., 0].astype(np.int64) | (c[..., 1].astype(np.int64) << 8) | (c[..., 2].astype(np.int64) << 16)
        return out[:h, :w]
    fn = {'BC1': t2d.decode_bc1, 'BC3': t2d.decode_bc3, 'BC4': t2d.decode_bc4, 'BC5': t2d.decode_bc5, 'BC7': t2d.decode_bc7}[fmt]
    return np.frombuffer(fn(data, W, H), np.uint8).reshape(H, W, 4)[:h, :w]

def rand_blocks(fmt, n, rng):
    out = bytearray(rng.randbytes(n * BS[fmt]))
    if fmt == 'BC7':
        for i in range(n):  # spread blocks evenly over modes 0-7 (+ a few reserved mode-8 blocks)
            mode = i % 9
            b0 = out[i * 16]
            if mode == 8:
                out[i * 16] = 0
            else:
                out[i * 16] = (b0 & ~((1 << (mode + 1)) - 1) & 0xFF) | (1 << mode)
    return bytes(out)

def run(fmt, w, h, seed):
    rng = random.Random(seed)
    bx, by = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    data = rand_blocks(fmt, bx * by, rng)
    with tempfile.TemporaryDirectory() as d:
        i, o, f = (os.path.join(d, x) for x in ('in.bin', 'out.bin', 'failed.txt'))
        open(i, 'wb').write(data)
        subprocess.run([HARNESS, fmt, i, o, str(w), str(h), f], check=True, capture_output=True)
        flipped = open(o, 'rb').read()
        failed = [int(x) for x in open(f).read().split()]
    a = decode(fmt, data, w, h)[::-1]
    b = decode(fmt, flipped, w, h)
    bsz = BS[fmt]
    mask = np.ones(a.shape[:2], bool)
    for off in failed:
        # failed block = untouched original block at its new place
        row, col = divmod(off, bx * bsz); col //= bsz
        src_row = (by - 1 - row) if h >= 4 else row
        assert flipped[off:off + bsz] == data[(src_row * bx + col) * bsz:(src_row * bx + col + 1) * bsz], 'failed block was changed'
        mask[row * 4:row * 4 + 4, col * 4:col * 4 + 4] = False
    diff = (a != b).any(axis=-1) & mask
    return int(diff.sum()), len(failed), bx * by

total_bad = 0
for fmt in BS:
    for (w, h) in [(64, 64), (256, 128), (8, 12), (16, 3), (16, 2), (8, 1), (4, 4)]:
        for seed in range(3 if fmt != 'BC7' else 12):
            bad, nf, nb = run(fmt, w, h, hash((fmt, w, h, seed)) & 0xFFFFFFFF)
            total_bad += bad
            if bad or (seed == 0):
                print(f'{fmt} {w}x{h} seed{seed}: wrong pixels {bad}, re-encode blocks {nf}/{nb}')
print('TOTAL wrong pixels', total_bad)
sys.exit(1 if total_bad else 0)
