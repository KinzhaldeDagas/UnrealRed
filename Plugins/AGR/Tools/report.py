#!/usr/bin/env python3
"""Turns a batch report and a benchmark into one local HTML page.
  report.py <batch folder> [benchmark folder] > page
Writes <batch folder>/index.html. Images are linked relative to it."""
import html, json, os, sys
from pathlib import Path


def cell(x, tag='td'): return f'<{tag}>{x}</{tag}>'
def table(head, rows): return '<div class=t><table><tr>'+''.join(cell(h, 'th') for h in head)+'</tr>'+''.join('<tr>'+''.join(map(cell, r))+'</tr>' for r in rows)+'</table></div>'


def main():
    batch = Path(sys.argv[1]).resolve()
    data = json.loads((batch/'report.json').read_text())
    bench, where = None, None
    if len(sys.argv) > 2:
        where = Path(sys.argv[2]).resolve()
        bench = json.loads((where/'benchmark.json').read_text())
    out = ['<!doctype html><meta charset=utf-8><title>AGR report</title><style>body{font:15px system-ui;margin:2em auto;max-width:1500px;padding:0 1em}'
           'table{border-collapse:collapse}td,th{padding:.3em .8em;text-align:left;border-bottom:1px solid #8884}.t{overflow-x:auto}'
           '.row{display:grid;grid-template-columns:repeat(3,1fr);gap:6px}img{max-width:100%}figure{margin:0}.bad{color:#c22}'
           '@media(prefers-color-scheme:dark){body{background:#181818;color:#ddd}}</style><h1>AGR report</h1>']
    ok = [a for a in data['assets'] if a['ok']]
    out.append(f'<p>{len(ok)} reconstructed, {data["failed"]} failed, algorithm version {data["algorithm"]}.</p>')
    for a in data['assets']:
        if not a['ok']: out.append(f'<p class=bad>{html.escape(a["input"])}: {html.escape(a["error"])}</p>')
    if bench:
        out.append(f'<p>GPU {html.escape(bench["gpu"])}, {bench.get("width", 0):.0f} x {bench.get("height", 0):.0f}. Nanite tessellation {"on" if bench["tessellation"] else "off"}. '
                   'Times are medians of whole GPU frames; "repeat" is the difference between two passes over the same view, so smaller differences than that mean nothing.</p>')
        if not bench['complete']: out.append('<p class=bad>The benchmark did not finish.</p>')
    for a in ok:
        r = a['reconstruction']
        name = a['asset'].split('.')[-1]
        out.append(f'<h2>{html.escape(name[3:])}</h2><p>{r["mode"]}, {r["sourceTriangles"]} to {r["triangles"]} triangles, {float(r["textureBytes"])/2**20:.1f} MB textures, built in {a["seconds"]:.1f} s. {html.escape(" ".join(n+"." for n in r["notes"]))}</p>')
        out.append(table(['Slot', 'Class', 'Confidence', 'Class / structure / reference / scale', 'Height, mm', 'Elements', 'Normal error', 'Nearest references', 'Note'],
                         [[html.escape(s['slot']), s['class'], f'{s["confidence"]:.2f}', f'{s["classConfidence"]:.2f} / {s["structureConfidence"]:.2f} / {s["referenceConfidence"]:.2f} / {s["scaleConfidence"]:.2f}',
                           f'{s["minMm"]:.1f} to {s["maxMm"]:.1f}', s['elements'], f'{s["normalErrorDeg"]:.2f}°', html.escape(', '.join(s['references'][:3])), html.escape(s['note'])] for s in r['surfaces']]))
        for p in sorted(batch.glob(name[3:]+'_*.png')):
            out.append(f'<figure><img src="{p.name}"><figcaption>Source, height, normal, regions, elements, confidence</figcaption></figure>')
        for v in [v for v in (bench or {}).get('views', []) if v['asset'] == name]:
            out.append(f'<h3>{v["view"].capitalize()}</h3><div class=row>'+''.join(
                f'<figure><img src="{os.path.relpath(where/f"{name}_{v['view']}_{s}.png", batch)}"><figcaption>{s}: {v[s+"_ms"]:.2f} ms at rest (repeat {v[s+"_repeat_ms"]:.2f}), {v[s+"_moving_ms"]:.2f} ms while its shadow is redrawn</figcaption></figure>' for s in ('original', 'shading', 'reconstructed'))+'</div>')
    (batch/'index.html').write_text('\n'.join(out))
    print(batch/'index.html')


if __name__ == '__main__': main()
