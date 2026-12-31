"""Summarise audits written by `launch-mac.sh audit`: coverage, GPU time and change of picture."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage as ndi


def picture(folder, level, view, kinds=('current','legacy')):
    try:
        a,b = (np.asarray(Image.open(folder/f'{level}_{view}_{k}.png').convert('RGB'),np.float32)/255 for k in kinds)
    except FileNotFoundError:
        return None
    a,b = a[125:],b[125:]  # below the HUD and radio messages
    ga,gb = a.mean(-1),b.mean(-1)
    detail = lambda g: float(np.std(g-ndi.gaussian_filter(g,2)))
    return dict(brightness=float(gb.mean()/max(ga.mean(),1e-4)),
                hue=float(np.abs((b.mean((0,1))/b.mean())-(a.mean((0,1))/a.mean())).max()),
                detail=detail(gb)/max(detail(ga),1e-5),
                broad=float(np.abs(ndi.gaussian_filter(ga,8)-ndi.gaussian_filter(gb,8)).mean()*255))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('folders',type=Path,nargs='+')
    for folder in parser.parse_args().folders:
        for level in json.loads((folder/'audit.json').read_text())['levels']:
            name = Path(level['level']).stem
            print(f'{folder.name}/{name}: screen '+', '.join(f'{k} {v:.1f}%' for k,v in level['screen_percent'].items() if v>=.05))
            deltas = []
            for view in sorted({t['view'] for t in level['timings']}):
                off,on = ([t['gpu_ms_median'] for t in level['timings'] if t['view']==view and t['legacy_pbr']==k] for k in (False,True))
                deltas.append(np.mean(on)-np.mean(off))
                p = picture(folder,name,view)
                same = [q['broad'] for k in ('current','legacy') if (q:=picture(folder,name,view,(k,k+'_repeat')))]
                print(f'  view {view}: GPU {np.mean(off):6.2f} -> {np.mean(on):6.2f} ms ({deltas[-1]:+.2f}, repeats differ {max(np.ptp(off),np.ptp(on)):.2f})'
                      +(f'  brightness x{p["brightness"]:.3f} tint {p["hue"]:.3f} fine detail x{p["detail"]:.2f} broad change {p["broad"]:.1f}/255' if p else '')
                      +(f' (by itself {max(same):.1f})' if same else ''))
            print(f'  mean GPU change {np.mean(deltas):+.2f} ms')


if __name__=='__main__':
    main()
