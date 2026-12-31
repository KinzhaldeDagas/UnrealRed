"""Fit UE's GGX model to the MERL BRDF database. Prints and stores class priors.

Data: W. Matusik, H. Pfister, M. Brand, L. McMillan, "A Data-Driven Reflectance
Model", ACM Transactions on Graphics 22(3), 759-769, 2003.
https://cdfg.mit.edu/wojciech/brdfdatabase/  https://doi.org/10.5281/zenodo.8101681
(CC BY-SA 4.0). Only the fitted numbers are kept, never the measurements.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
import json
from pathlib import Path
import re
import zipfile

import numpy as np
from scipy.optimize import least_squares

# Which samples stand for which class. Classes not listed have no counterpart
# in the database: it holds no stone walls, concrete, brick, soil or rust.
CLASSES = {
    'painted_metal': 'dark-blue-paint dark-red-paint light-red-paint orange-paint purple-paint white-paint yellow-paint',
    'metal': 'aluminium nickel', 'steel': 'steel ss440', 'bronze': 'alum-bronze brass',
    'wood': 'cherry-235 colonial-maple-223 fruitwood-241 ipswich-pine-221 natural-209 pickled-oak-260 special-walnut-224',
    'fabric': 'beige-fabric black-fabric blue-fabric green-fabric light-brown-fabric pink-fabric pink-fabric2 '
              'red-fabric red-fabric2 white-fabric white-fabric2 pink-felt',
    'polished_stone': 'white-marble pink-jasper black-obsidian aventurnine',
}
# Above this error (of the cube root) the lobe does not describe the sample.
# Polished metals and stones fail: their highlight is narrower than the fit can
# follow, and the F0 it settles on is far below any real metal's.
USABLE = .04
CONDUCTORS = ('metal','steel','bronze')
SCALE = np.array([1/1500,1.15/1500,1.66/1500])[:,None,None]


def load(raw):
    if tuple(np.frombuffer(raw[:12],'<i4'))!=(90,90,180) or len(raw)!=12+90*90*180*24:
        raise ValueError('not a MERL measurement')
    # Average over phi-d: the fitted model is isotropic and has no such term.
    data = np.frombuffer(raw,'<f8',offset=12).reshape(3,90,90,180)*SCALE[...,None]
    good = (data>=0).all(0)
    return (np.where(good,data,0).sum(-1)/np.maximum(good.sum(-1),1)),good.mean(-1)>.5


def model(p,th,td,metal):
    """Lambert plus UE's GGX, approximate joint Smith and Schlick, phi-d = 90 degrees."""
    a = max(p[0],.02)**2
    f0 = p[1:4] if metal else np.repeat(p[1],3)
    albedo = np.zeros(3) if metal else p[2:5]
    nh,vh = np.cos(th),np.cos(td)
    nl = nv = nh*vh
    d = a*a/(np.pi*((nh*a*a-nh)*nh+1)**2)
    vis = .5/np.maximum(nl*(nv*(1-a)+a)+nv*(nl*(1-a)+a),1e-6)
    f = f0[:,None]+(1-f0[:,None])*(1-vh)**5
    return albedo[:,None]/np.pi+d*vis*f


def fit(job):
    name,raw,metal = job
    brdf,good = load(raw)
    # theta-h is sampled quadratically: index = 90*sqrt(theta/90 degrees).
    th = np.radians(((np.arange(90)+.5)/90)**2*90)[:,None]
    td = np.radians(np.arange(90)+.5)[None]
    th,td = np.broadcast_arrays(th,td)
    use = good & (np.degrees(td)<70) & (np.cos(th)*np.cos(td)>.17)
    th,td = th[use],td[use]
    target = brdf[:,use]
    weight = np.sqrt(np.cos(th)*np.cos(td))
    # Cube root keeps the highlight from drowning everything else.
    want = np.cbrt(target*weight)
    n = 4 if metal else 5
    best = None
    for start in (.15,.35,.6):
        x = np.r_[start,[.6]*3] if metal else np.r_[start,.04,np.clip(np.median(target,1)*np.pi,.01,.9)]
        r = least_squares(lambda p:(np.cbrt(model(p,th,td,metal)*weight)-want).ravel(),x,
                          bounds=(np.r_[.02,np.zeros(n-1)],np.ones(n)))
        if best is None or r.cost<best.cost:
            best = r
    return dict(material=name,roughness=round(float(best.x[0]),3),f0=[round(float(v),4) for v in best.x[1:4 if metal else 2]],
                rms=round(float(np.sqrt(np.mean(best.fun**2))),4))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('archive',type=Path)
    parser.add_argument('output',type=Path)
    args = parser.parse_args()
    result = {}
    with zipfile.ZipFile(args.archive) as z:
        names = {Path(n).stem:n for n in z.namelist() if re.fullmatch(r'(.*/)?brdfs/[\w-]+\.binary',n)}
        jobs = ((m,z.read(names[m]),c in CONDUCTORS) for c,ms in CLASSES.items() for m in ms.split())
        with ProcessPoolExecutor(3) as pool:
            fits = {}
            pending = []
            for job in jobs:  # three files in memory at a time
                pending.append(pool.submit(fit,job))
                if len(pending)==3:
                    for p in pending: fits[p.result()['material']] = p.result()
                    pending = []
            for p in pending: fits[p.result()['material']] = p.result()
    for name,members in CLASSES.items():
        rows = [fits[m] for m in members.split()]
        good = [r for r in rows if r['rms']<=USABLE]
        result[name] = dict(samples=rows,usable=len(good))
        if not good:
            print(f'{name:15} no usable fit, best error {min(r["rms"] for r in rows):.3f}')
            continue
        rough = [r['roughness'] for r in good]
        f0 = float(np.median([np.mean(r['f0']) for r in good]))
        result[name].update(roughness=round(float(np.median(rough)),3),range=[min(rough),max(rough)],f0=round(f0,4))
        print(f"{name:15} {len(good)} of {len(rows)} usable  roughness {np.median(rough):.3f} [{min(rough):.3f}, {max(rough):.3f}]  F0 {f0:.4f}  specular {f0/.08:.2f}")
    args.output.write_text(json.dumps(dict(source='MERL BRDF Database, Matusik et al. 2003, doi:10.5281/zenodo.8101681, CC BY-SA 4.0',classes=result),indent=1))


if __name__=='__main__':
    main()
