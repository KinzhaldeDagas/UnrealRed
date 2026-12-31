#!/usr/bin/env python3
"""Audit every placed RFL light and write per-light proposed values. Read-only for the game.

Usage (from the project root):
  python3 -I docs/lighting/extract_lights.py "Red Faction" lights.json
  python3 -I docs/lighting/audit_lights.py lights.json "Red Faction" docs/lighting
"""
import collections, csv, json, math, re, struct, sys, glob

lights_json, game_dir, out_dir = sys.argv[1:4]
levels = json.load(open(lights_json))

def level_ambient():
    """Level ambient colour from section 0x900."""
    out = {}
    for path in glob.glob(game_dir + '/*.vpp'):
        with open(path, 'rb') as f:
            _, _, n, _ = struct.unpack('<4I', f.read(16))
            f.seek(2048); d = f.read(n * 64)
            off = 2048 + ((n * 64 + 2047) // 2048) * 2048
            for i in range(n):
                name = d[i*64:i*64+60].split(b'\0')[0].decode('latin1').lower()
                size = struct.unpack_from('<I', d, i*64+60)[0]
                if name.endswith('.rfl'):
                    f.seek(off); b = f.read(size)
                    pos = 28
                    for _ in range(2):
                        pos += 2 + struct.unpack_from('<H', b, pos)[0]
                    for _ in range(struct.unpack_from('<I', b, 20)[0]):
                        if pos + 8 > len(b): break
                        t, sz = struct.unpack_from('<II', b, pos); pos += 8
                        if t == 0x900:
                            q = pos + 2 + struct.unpack_from('<H', b, pos)[0] + 4
                            out[name[:-4]] = list(b[q:q+3])
                        pos += sz
                off += (size + 2047) // 2048 * 2048
    return out

def lum(rgb): return 0.2126*rgb[0] + 0.7152*rgb[1] + 0.0722*rgb[2]
def srgb_to_linear(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
def clamp(v, a, b): return max(a, min(b, v))
def saturation(rgb): return 0.0 if max(rgb) == 0 else 1 - min(rgb) / max(rgb)

def classify(l):
    n = l['script'].lower(); r, g, b = l['rgb']; rng = l['range_m']
    if l['intensity'] <= 0 or not l['enabled']: return 'off'
    if 'redbar' in n or (r > 200 and g < 40 and b < 40): return 'signal'
    if 'glowstick' in n and 'fill' not in n: return 'glowstick'
    if re.search(r'fill|ambient|brightenfaces|under', n): return 'fill'
    if re.search(r'mine ?light|minelight|lantern', n): return 'mine_lamp'
    if re.search(r'officelight|admin_', n): return 'office_panel'
    if re.search(r'street|pole.?light|big spot|runway|^directional|exterior spot|spotlight|shoplight spot', n): return 'flood'
    if re.search(r'tube|long light|wedge', n) or l['type'] == 'tube': return 'tube_fixture'
    if l['type'] == 'spot': return 'spot_fixture'
    if rng >= 15 and l['intensity'] <= 0.75: return 'fill'
    if rng <= 2.5: return 'accent'
    return 'practical'

# class: (source radius cm, may take a shadow slot, specular scale, volumetric)
# The source radius only shows on unshadowed lamps: RedFactionImportedLevelActorShadows.cpp
# clamps every shadowed lamp to 2 cm.
RULES = {
    'mine_lamp':    (8,  True,  0.5,  0.6),
    'tube_fixture': (3,  True,  0.5,  0.2),
    'office_panel': (25, True,  0.5,  0.1),
    'spot_fixture': (6,  True,  0.5,  0.8),
    'flood':        (20, True,  0.5,  1.0),
    'practical':    (12, True,  0.35, 0.3),
    'accent':       (4,  False, 0.2,  0.0),
    'signal':       (3,  False, 0.3,  0.2),
    'glowstick':    (2,  False, 0.3,  0.3),
    'fill':         (40, False, 0.0,  0.0),
    'off':          (0,  False, 0.0,  0.0),
}

ambient = level_ambient()
rows, summary = [], []
for name in sorted(levels):
    ls = levels[name]['lights']
    amb = ambient.get(name, [51, 51, 51])
    pressure = clamp(lum([c/255 for c in amb])*0.45 + min(len(ls)/96, 1)*0.9, 0, 1)
    base = 4.6 + (3.2 - 4.6) * pressure
    seen = {}
    level_rows = []
    for l in ls:
        cls = classify(l)
        src, shadow, spec, vol = RULES[cls]
        rng_m = max(l['range_m'] - 0.1, 0.1) if l['type'] == 'tube' else l['range_m']
        R = rng_m * 100
        reach = clamp((R/250)**2, 0.02, 1)
        now = min(l['intensity'] * (4200 if l['type'] == 'spot' else 3600) * base * reach, 450000 if R else 0)
        # Above 2.5 m the current power no longer follows the authored range.
        if cls in ('fill', 'off') or R <= 250:
            factor = 1.0
        else:
            factor = clamp(R/400, 0.75, 4.0)
        new = now * factor
        falloff = 'exponent_2' if cls == 'fill' else 'inverse_square'
        if cls == 'fill': new = l['intensity']          # non-inverse-square units, to calibrate
        casts = shadow and R >= 300 and l['intensity'] >= 0.25
        lin = [srgb_to_linear(c) for c in l['rgb']]
        r, g, b = l['rgb']
        flags = []
        key = (l['type'], tuple(round(x/10) for x in l['pos']), tuple(l['rgb']), round(rng_m, 2),
               round(l['intensity'], 2), tuple(round(x, 2) for x in l['fwd']))
        if key in seen: flags.append(f'duplicate_of_{seen[key]}')
        else: seen[key] = l['uid']
        if cls == 'off': flags.append('zero_or_disabled')
        if saturation(l['rgb']) >= 0.15 and cls != 'off': flags.append('colour_washed_out_today')
        if g >= r and g > 230 and b < 0.8*g: flags.append('green_cast_review')
        if R > 250 and factor >= 2: flags.append('underpowered_for_range')
        if R > 250 and factor < 1: flags.append('overpowered_for_range')
        if cls == 'fill': flags.append('fill_should_not_hotspot')
        if l['intensity'] > 2: flags.append('authored_intensity_above_2')
        if R >= 3000 and cls not in ('fill', 'flood'): flags.append('very_long_range_review')
        level_rows.append(dict(
            level=name, uid=l['uid'], name=l['script'], type=l['type'], cls=cls,
            x_cm=round(l['pos'][0]), y_cm=round(l['pos'][1]), z_cm=round(l['pos'][2]),
            authored_rgb='#%02X%02X%02X' % (r, g, b),
            authored_intensity=round(l['intensity'], 3), range_m=round(rng_m, 2),
            tube_length_m=round(l['tube_m'], 2),
            now_unitless=round(now, 1), now_candela=round(now*16/1e4, 2),
            new_linear_rgb='%.3f %.3f %.3f' % tuple(lin),
            review_linear_rgb=('%.3f %.3f %.3f' % (lin[0], min(lin[1], lin[0]*0.9), lin[2])) if 'green_cast_review' in flags else '',
            new_intensity=round(new, 2), new_intensity_units='exponent' if cls == 'fill' else 'unitless',
            new_power_factor=round(factor, 2), new_falloff=falloff,
            new_source_radius_cm=src, new_shadow_eligible='yes' if casts else 'no',
            new_specular_scale=spec, new_volumetric=vol, flags=' '.join(flags)))
    rows += level_rows
    c = collections.Counter(x['cls'] for x in level_rows)
    want = sum(x['new_shadow_eligible'] == 'yes' for x in level_rows)
    summary.append(dict(level=name, lights=len(ls), ambient='#%02X%02X%02X' % tuple(amb),
        shadow_eligible=want,
        **{k: c[k] for k in RULES}))

def write(path, data):
    with open(path, 'w', newline='') as f:
        w = csv.DictWriter(f, fieldnames=list(data[0])); w.writeheader(); w.writerows(data)
write(out_dir + '/light_audit.csv', rows)
write(out_dir + '/level_summary.csv', summary)

N = len(rows)
print('lights', N, 'levels', len(summary))
print('classes', collections.Counter(x['cls'] for x in rows).most_common())
flags = collections.Counter(re.sub(r'duplicate_of_\d+', 'duplicate', f) for x in rows for f in x['flags'].split())
print('flags', flags.most_common())
print('levels over 32', sum(s['lights'] > 32 for s in summary))
w = sorted(s['shadow_eligible'] for s in summary)
print('shadow eligible median/p90/max', w[len(w)//2], w[int(.9*len(w))], w[-1])
p = sorted(x['now_candela']*4*math.pi for x in rows if x['cls'] != 'off')
print('candela today p10/50/90', [round(p[int(q*len(p))]/(4*math.pi), 1) for q in (.1, .5, .9)])
