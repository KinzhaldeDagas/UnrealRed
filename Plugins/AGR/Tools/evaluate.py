"""Test the reconstruction core without Unreal.

  evaluate.py scans  <references dir> <priors.tsv> <out>   shape against real scans, each left out of the priors
  evaluate.py sheet  <out> name=path[:tile_mm[:class]] ... contact sheet for old textures

Scans are shrunk to 64 texels per metre and 16 bit colour first, like a texture of 2001.
"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
CORE = HERE.parent/'Source'/'AGRCore'
PRIORS = HERE.parent/'Data'/'priors.tsv'


def build(target):
    sources = [*sorted((CORE/'Private').glob('AGR[CNSK]*.cpp')), HERE/'agr_cli.cpp']
    newest = max(p.stat().st_mtime for p in [*sources, *CORE.rglob('*.h')])
    if not target.exists() or target.stat().st_mtime < newest:
        subprocess.run(['clang++', '-std=c++20', '-O3', '-Wall', '-Wextra', '-Wshadow', '-Werror', f'-I{CORE/"Public"}',
                        *map(str, sources), '-o', str(target)], check=True)
    return target


def run(tool, priors, out, name, rgb, tile, repeat=True, material='', extra=()):
    h, w = rgb.shape[:2]
    data = f'{w} {h} {tile[0]} {tile[1]} {int(repeat)} {name} {material}\n'.encode()+rgb.tobytes()
    p = subprocess.run([tool, priors, out, *extra], input=data, capture_output=True, check=True)
    info = json.loads(p.stdout)
    if info['ok']:
        raw = np.fromfile(Path(out)/f'{name}.raw', 'f4').reshape(-1, info['h'], info['w'])
        info['maps'] = dict(zip(('height', 'macro', 'meso', 'micro', 'ao', 'region', 'element'), raw))
    return info


def band(x, mm, low, high):
    f = np.fft.fft2(x-x.mean())
    r = np.hypot(np.fft.fftfreq(x.shape[1], mm)[None], np.fft.fftfreq(x.shape[0], mm)[:, None])
    return np.fft.ifft2(f*((r >= 1/high) & (r <= 1/low))).real


def corr(a, b):
    a, b = a-a.mean(), b-b.mean()
    return float((a*b).mean()/max(a.std()*b.std(), 1e-12))


def scans(root, priors, out):
    root, out = Path(root), Path(out)
    out.mkdir(parents=True, exist_ok=True)
    tool = build(out/'agr_cli')
    lines = Path(priors).read_text().splitlines(True)
    db = json.loads((HERE.parents[1]/'LegacyPBR'/'Data'/'references.json').read_text())
    entries = [e for e in db['entries'] if e['source'] == 'polyhaven' and e.get('size_mm') and (root/'polyhaven'/e['id']/'height.png').exists()]

    def one(e):
        folder = root/'polyhaven'/e['id']
        size = e['size_mm']
        n = [int(np.clip(2**round(np.log2(s/15.625)), 64, 512)) for s in size]
        with Image.open(folder/'color.jpg') as im:
            rgb = np.asarray(im.convert('RGB').resize(n, Image.Resampling.BOX))
        rgb = (rgb & np.array([0xF8, 0xFC, 0xF8], 'u1'))
        with tempfile.NamedTemporaryFile('w', suffix='.tsv', dir=out) as own:
            own.writelines(x for x in lines if f'\t{e["id"]}\t' not in x)
            own.flush()
            r = run(tool, own.name, out, e['id'], rgb, size, True, e['material'], ('size=512',))
        if not r['ok']:
            return None
        h = r['maps']['height'].astype('f8')
        with Image.open(folder/'height.png') as im:
            a = np.asarray(im)
            a = a[..., 0] if a.ndim == 3 else a
        truth = np.asarray(Image.fromarray(a.astype('f4')).resize(h.shape[::-1], Image.Resampling.BOX), 'f8')
        luma = np.asarray(Image.fromarray(rgb).convert('L').resize(h.shape[::-1], Image.Resampling.BICUBIC), 'f8')
        if truth.std() < 1e-6:
            return None  # one published height map is blank
        mm, low = size[0]/h.shape[1], 2*max(s/k for s, k in zip(size, n))
        t = band(truth, mm, low, 1024)
        # Are the joints we found really lower than the rest? 0 is chance, positive is right.
        j, local = r['maps']['region'] == 1, band(truth, mm, low, 300)
        sunk = float((local[~j].mean()-local[j].mean())/local.std()) if j.any() and not j.all() else np.nan
        depth = {k: v for k, v in e['height_rms_mm'].items() if v and low <= int(k) <= 512}
        real = np.sqrt(sum(v*v for v in depth.values())) if depth else np.nan
        return dict(id=e['id'], material=e['material'], ours=corr(band(h, mm, low, 1024), t), tone=corr(band(luma, mm, low, 1024), t),
                    structure=r['c_structure'], elements=r['elements'], sunk=sunk, depth=float(band(h, mm, low, 1024).std()/real),
                    normal=r['normal_error'], seam=r['seam'], spectrum=r['spectrum'])
    with ThreadPoolExecutor(min(6, os.cpu_count())) as pool:
        rows = [r for r in pool.map(one, entries) if r]
    (out/'scans.json').write_text(json.dumps(rows, indent=1))
    print(f'{"class":18}{"n":>3} {"ours":>7}{"tone":>7}{"better":>8}{"depth x":>9}{"joints sunk":>13}')
    # Rules were chosen while looking at one half only. Judge by the other.
    for i, r in enumerate(sorted(rows, key=lambda r: hashlib.md5(r['id'].encode()).hexdigest())):
        r['tuning'] = i % 2 == 0
    laid = ('brick', 'masonry', 'ceramic', 'polished_stone', 'stone')
    groups = [(g, lambda r, g=g: r['material'] == g) for g in sorted({r['material'] for r in rows})]
    groups += [('all', lambda r: True), ('laid, tuning half', lambda r: r['material'] in laid and r['tuning']),
               ('laid, held out', lambda r: r['material'] in laid and not r['tuning']), ('all, held out', lambda r: not r['tuning'])]
    for g, keep in groups:
        s = [r for r in rows if keep(r)]
        good = sum(r['ours'] > r['tone'] for r in s)
        d = np.nanmedian([r['depth'] for r in s])
        print(f'{g:18}{len(s):3} {np.mean([r["ours"] for r in s]):7.3f}{np.mean([r["tone"] for r in s]):7.3f}{good:5}/{len(s):<3}{d:8.2f}{np.nanmean([r["sunk"] for r in s] or [np.nan]):10.2f}')
    print('worst normal error deg', max(r['normal'] for r in rows), ' worst seam ratio', max(r['seam'] for r in rows))
    return rows


def shade(h, mm, light=(-.62, -.5, .6)):
    dy, dx = (np.gradient(np.pad(h, 1, mode='wrap'), mm, axis=a)[1:-1, 1:-1] for a in (0, 1))
    n = np.stack([-dx, -dy, np.ones_like(h)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    l = np.array(light)/np.linalg.norm(light)
    return np.clip(n@l, 0, 1)


def sheet(out, items):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    tool = build(out/'agr_cli')

    def one(item):
        name, rest = item.split('=', 1)
        path, *more = rest.split(':')
        rgb = np.asarray(Image.open(path).convert('RGB'))
        tile = float(more[0]) if more and more[0] else 15.625*rgb.shape[1]
        r = run(tool, PRIORS, out, name, rgb, (tile, tile*rgb.shape[0]/rgb.shape[1]), True, more[1] if len(more) > 1 else '')
        return rgb, r
    with ThreadPoolExecutor(6) as pool:
        rows = list(pool.map(one, items))
    s = 250
    page = Image.new('RGB', (6*(s+4), len(rows)*(s+20)))
    draw = ImageDraw.Draw(page)
    pal = np.array([[90, 90, 90], [30, 60, 200], [220, 40, 40], [240, 220, 40], [200, 110, 30]], 'u1')
    for y, (rgb, r) in enumerate(rows):
        if not r['ok']:
            draw.text((4, y*(s+20)), f'{r["name"]}: {r["reason"]}', fill='white')
            continue
        m, mm = r['maps'], r['texel']
        el = m['element'].astype(int)
        tiles = [rgb, pal[m['region'].astype(int)], np.stack([(el*k % 200+40) for k in (37, 91, 151)], -1).astype('u1'),
                 np.interp(m['height'], (r['min'], r['max']), (0, 255)).astype('u1'), (255*shade(m['height'], mm)).astype('u1'),
                 (np.clip(rgb.repeat(1, 0)/255., 0, 1)*255).astype('u1')]
        lit = np.asarray(Image.fromarray(rgb).resize(m['height'].shape[::-1], Image.Resampling.BICUBIC))/255.
        lin = lit**2.2*(shade(m['height'], mm)[..., None]*1.5+.08)*m['ao'][..., None]
        tiles[5] = (255*np.clip(lin, 0, 1)**(1/2.2)).astype('u1')
        for x, t in enumerate(tiles):
            page.paste(Image.fromarray(t).convert('RGB').resize((s, s), Image.Resampling.LANCZOS), (x*(s+4), y*(s+20)+18))
        draw.text((4, y*(s+20)+3), f'{r["name"]}  {r["class"]}  conf {r["confidence"]:.2f} structure {r["c_structure"]:.2f}  elements {r["elements"]} fixtures {r["fixtures"]}'
                  f'  {r["min"]:.1f}..{r["max"]:.1f} mm  rms {r["macro"]:.2f}/{r["meso"]:.2f}/{r["micro"]:.2f}  joint {r["joint_mm"]:.0f} mm', fill='white')
    page.save(out/'sheet.png')


if __name__ == '__main__':
    if sys.argv[1] == 'scans':
        scans(*sys.argv[2:5])
    else:
        sheet(sys.argv[2], sys.argv[3:])
