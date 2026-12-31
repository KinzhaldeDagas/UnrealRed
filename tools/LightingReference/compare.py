"""Traces every view of an audit run made with -RFAuditScene and compares the
game's picture with it.
  python3 compare.py <audit folder> <game data folder> <pathtrace binary> [samples]
Writes <view>_reference.jpg (game, then reference with bounce, then lamps only).
"""
import glob, io, json, os, struct, subprocess, sys
import numpy as np
from PIL import Image
folder, game, tracer = sys.argv[1:4]
samples = sys.argv[4] if len(sys.argv) > 4 else '64'
W, H = 480, 270
decode = lambda v: np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055) ** 2.4)
encode = lambda v: np.where(v <= .0031308, v * 12.92, 1.055 * np.clip(v, 1e-9, None) ** (1 / 2.4) - .055)
LUMA = np.array([.2126, .7152, .0722])

def mean_colour(name, data):
    """Mean linear colour of a TGA, or of the first frame of a VBM."""
    if name.endswith('.vbm'):
        magic, _, w, h, kind = struct.unpack_from('<5I', data)
        if magic != 0x6d62762e: raise ValueError('not a VBM')
        v = np.frombuffer(data, '<u2', w * h, 32).astype(int)
        shifts, bits = [((10, 5, 0), (5, 5, 5)), ((8, 4, 0), (4, 4, 4)), ((11, 5, 0), (5, 6, 5))][kind]
        rgb = np.stack([(v >> s & (1 << b) - 1) / ((1 << b) - 1) for s, b in zip(shifts, bits)], -1)
    else: rgb = np.asarray(Image.open(io.BytesIO(data)).convert('RGB'), float).reshape(-1, 3) / 255
    return decode(rgb).mean(0).tolist()

def texture_colours():
    """Mean colour of every texture the scenes use, from the game's archives."""
    cache = os.path.join(folder, 'colours.json')
    if os.path.exists(cache): return cache
    wanted = {s['texture'].lower() for f in glob.glob(folder + '/*.scene.json') for s in json.load(open(f))['surfaces']}
    out = {}
    for path in glob.glob(game + '/**/*.vpp', recursive=True):
        with open(path, 'rb') as f:
            _, _, n, _ = struct.unpack('<4I', f.read(16)); f.seek(2048); d = f.read(n * 64)
            at = 2048 + (n * 64 + 2047) // 2048 * 2048
            for i in range(n):
                name = d[i*64:i*64+60].split(b'\0')[0].decode('latin1').lower()
                size = struct.unpack_from('<I', d, i*64+60)[0]
                if name in wanted and name not in out:
                    f.seek(at)
                    try: out[name] = mean_colour(name, f.read(size))
                    except Exception as e: print('unreadable', name, e)
                at += (size + 2047) // 2048 * 2048
    names = {s['texture']: out[s['texture'].lower()] for f in glob.glob(folder + '/*.scene.json')
             for s in json.load(open(f))['surfaces'] if s['texture'].lower() in out}
    json.dump(names, open(cache, 'w'))
    print(f'{len(out)} of {len(wanted)} textures have a colour; the rest are traced as 20% grey')
    return cache

# Undoes the fixed part of the Unreal look's colour grade (gain 1.4, contrast 1.2).
TO_ACES = np.array([[.6131, .3395, .0474], [.0702, .9164, .0134], [.0206, .1096, .8698]])
def scene_light(path):
    x = decode(np.asarray(Image.open(path).convert('RGB').resize((W, H), Image.BOX), float) / 255) @ TO_ACES.T
    x = .18 * (np.clip(x / 1.4, 1e-6, None) / .18) ** (1 / 1.2)
    return np.clip(x @ np.linalg.inv(TO_ACES).T, 0, None) @ LUMA
def blocks(y):
    """Mean light of 10-pixel blocks, without the rows that hold the HUD."""
    return y[40:].reshape(23, 10, 48, 10).mean((1, 3)).ravel()
def error(game, ref):
    """Typical difference in stops once exposure is matched, and rank agreement."""
    ok = ref > np.percentile(ref, 5)
    a, b = np.log2(game[ok] + 1e-4), np.log2(ref[ok] + 1e-6)
    d = a - b; d -= np.median(d)
    r = np.corrcoef(a.argsort().argsort(), b.argsort().argsort())[0, 1]
    return np.sqrt(np.mean(np.clip(d, -6, 6) ** 2)), r

colours = texture_colours()
total = {}
for scene in sorted(glob.glob(folder + '/*.scene.json')):
    stem = scene[:-len('.scene.json')]; level, state = os.path.basename(stem).rsplit('_', 1)
    done = subprocess.run([tracer, scene, stem + '.triangles', colours, stem + '_ref', samples, str(W), str(H)], capture_output=True, text=True)
    if done.returncode: print(level, state, done.stderr.strip()); continue
    for view in range(len(json.load(open(scene))['cameras'])):
        shot = f'{folder}/{level}_{view}_{state}.png'
        if not os.path.exists(shot): continue
        t = np.fromfile(f'{stem}_ref_{view}.bin', np.float32).reshape(H, W, 6)
        direct, all_ = t[..., :3] @ LUMA, t[..., 3:] @ LUMA
        lit = (all_ > 0.01).mean()
        if lit < .5: print(f'{level}_{view} {state:7} skipped: lamps reach only {lit:.0%} of the picture'); continue
        g, a, d = blocks(scene_light(shot)), blocks(all_), blocks(direct)
        e, r = error(g, a); e0, _ = error(g, d)
        bounce = 1 - direct.sum() / max(all_.sum(), 1e-9)
        print(f'{level}_{view} {state:7} off by {e:.2f} stops (lamps only {e0:.2f}), rank {r:.2f}, bounce {bounce:4.0%} of light, mean {all_.mean():7.2f} cd/m2, lit {lit:.0%}')
        total.setdefault(state, []).append((e, r, bounce))
        scale = .18 / max(np.median(all_), 1e-4)
        show = lambda c: (np.clip(encode(np.clip(c * scale / (1 + c * scale * .6), 0, 1)), 0, 1) * 255).astype(np.uint8)
        strip = np.concatenate([np.asarray(Image.open(shot).convert('RGB').resize((W, H))), show(t[..., 3:]), show(t[..., :3])], 1)
        Image.fromarray(strip).save(f'{folder}/{level}_{view}_{state}_reference.jpg', quality=88)
for state, v in total.items(): print(state, 'mean: stops, rank, bounce share', np.round(np.mean(v, 0), 3))
