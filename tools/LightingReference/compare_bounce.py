"""Checks RF.BouncedLight's own numbers, before any exposure or colour grade.
  python3 compare_bounce.py <audit folder> <pathtrace binary> [samples]
Needs an audit run made with -RFAuditScene that compare.py has seen, for the
texture colours. Compares lux of bounced light on what each view shows.
"""
import glob, json, os, subprocess, sys
import numpy as np
folder, tracer = sys.argv[1:3]
samples = sys.argv[3] if len(sys.argv) > 3 else '256'
W, H = 240, 135
LUMA = np.array([.2126, .7152, .0722])

def basis(n):
    x, y, z = n.T
    return np.stack([np.full_like(x, .282095), -.488603*y, .488603*z, -.488603*x, 1.092548*x*y,
                     -1.092548*y*z, .315392*(3*z*z-1), -1.092548*x*z, .546274*(x*x-y*y)], -1)
SPREAD = np.array([np.pi] + [2*np.pi/3]*3 + [np.pi/4]*5)

def shown(path, at, n):
    """Lux the volume gives at places in cm: what the shader blends."""
    raw = np.fromfile(path, np.float32); origin, step = raw[:3], raw[3]
    size = raw[4:7].astype(int); light = raw[7:].reshape(size[2], size[1], size[0], 9, 3)
    p = (at - origin) / step; low = np.floor(p).astype(int); part = p - low; out = np.zeros((len(at), 3))
    inside = ((low >= 0) & (low + 1 < size)).all(1)
    y = basis(n) * SPREAD
    for c in range(8):
        d = np.array([c & 1, c >> 1 & 1, c >> 2]); q = np.clip(low + d, 0, size - 1)
        w = np.prod(np.where(d, part, 1 - part), 1)
        out += w[:, None] * np.einsum('pi,pic->pc', y, light[q[:, 2], q[:, 1], q[:, 0]])
    return np.where(inside[:, None], np.clip(out, 0, None), 0)

rows = []
for bounce in sorted(glob.glob(folder + '/*.bounce')):
    stem = bounce[:-len('.bounce')]
    done = subprocess.run([tracer, stem + '.scene.json', stem + '.triangles', folder + '/colours.json', stem + '_lux',
                           samples, str(W), str(H), 'bounce'], capture_output=True, text=True)
    if done.returncode: print(os.path.basename(stem), done.stderr.strip()); continue
    for view in range(len(json.load(open(stem + '.scene.json'))['cameras'])):
        t = np.fromfile(f'{stem}_lux_{view}.bin', np.float32).reshape(-1, 9)
        hit = np.linalg.norm(t[:, 6:], axis=1) > .5
        got = np.zeros((len(t), 3)); got[hit] = shown(bounce, t[hit, :3] * 100, t[hit, 6:])
        # Blocks of 5 pixels take the noise out of the reference.
        block = lambda v: (v @ LUMA).reshape(H // 5, 5, W // 5, 5).mean((1, 3)).ravel()
        a, b = block(got), block(t[:, 3:6]); ok = b > max(np.percentile(b, 5), 1e-3)
        if ok.mean() < .3: print(f'{os.path.basename(stem)}_{view} skipped: hardly any bounced light'); continue
        d = np.log2((a[ok] + 1e-4) / (b[ok] + 1e-4))
        rank = np.corrcoef(a[ok].argsort().argsort(), b[ok].argsort().argsort())[0, 1]
        rows.append((a[ok].sum() / b[ok].sum(), np.median(d), np.sqrt(np.mean(np.clip(d, -6, 6) ** 2)), rank))
        print(f'{os.path.basename(stem)}_{view} total {rows[-1][0]:.2f} of reference, middle {rows[-1][1]:+.2f} stops, off by {rows[-1][2]:.2f} stops, rank {rank:.2f}, reference mean {b.mean():.2f} lux')
if rows: print('mean: total, middle, stops, rank', np.round(np.mean(rows, 0), 3))
