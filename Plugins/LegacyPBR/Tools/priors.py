"""What a class of real materials looks like in numbers, and how to use that on old pictures.

Heights are millimetres and sizes are real. Shape at a scale the picture has
comes from the picture; how deep it is comes from the references. Everything
finer than a texel comes from the references alone.
"""
from functools import lru_cache
import json
import math
from pathlib import Path

import numpy as np

DATABASE = Path(__file__).resolve().parents[1]/'Data'/'references.json'
# Octaves by wavelength in mm: [4,8), [8,16) ... [2048,4096).
BANDS = tuple(4*2**i for i in range(10))
PLATE_MM, PLATE_PIXELS = 512, 1024


@lru_cache(maxsize=4)
def database(path=DATABASE):
    return json.loads(Path(path).read_text())


def frequencies(shape, mm):
    """Cycles per mm along x, along y, and their length."""
    x,y = np.meshgrid(np.fft.fftfreq(shape[1],mm[1]),np.fft.fftfreq(shape[0],mm[0]))
    return x,y,np.hypot(x,y)


def octave(length, low):
    """Share of a frequency in an octave. Neighbours add up to one, so nothing rings."""
    with np.errstate(divide='ignore'):
        at = -np.log2(np.maximum(length,1e-12)*low*1.4142135)  # 0 in the middle, +-1 at the next
    return np.where(length>0,np.cos(np.clip(at,-1,1)*np.pi/2)**2,0)


def split(picture, mm, bands=BANDS):
    """Band-passed copies of a repeating picture, None where it cannot hold the band."""
    f = np.fft.fft2(picture)
    length = frequencies(picture.shape,mm)[2]
    result = {}
    for low in bands:
        w = octave(length,low)
        if low>=1.95*max(mm) and w.any():
            result[low] = np.fft.ifft2(f*w).real
    return result


def integrate(dx, dy, mm):
    """Height whose slopes are closest to dx, dy (Frankot-Chellappa). The picture repeats."""
    x,y,_ = frequencies(dx.shape,mm)
    # The exact response of the central difference used by slopes().
    wx,wy = (np.sin(2*np.pi*v*m)/m for v,m in ((x,mm[1]),(y,mm[0])))
    power = wx**2+wy**2
    f = -1j*(wx*np.fft.fft2(dx)+wy*np.fft.fft2(dy))/np.where(power>1e-12,power,1)
    return np.fft.ifft2(np.where(power>1e-12,f,0)).real


def slopes(height, mm):
    return ((np.roll(height,-1,1)-np.roll(height,1,1))/(2*mm[1]),
            (np.roll(height,-1,0)-np.roll(height,1,0))/(2*mm[0]))


def occlusion(height, mm):
    """Sky lost to the horizon in eight directions, from real heights and distances."""
    lost = np.zeros_like(height)
    for i,j in ((0,1),(1,1),(1,0),(1,-1),(0,-1),(-1,-1),(-1,0),(-1,1)):
        step = np.hypot(i*mm[0],j*mm[1])
        rise = np.maximum.reduce([(np.roll(height,(-i*d,-j*d),(0,1))-height)/(d*step) for d in (1,2,4,8)]).clip(0)
        lost += rise**2/(1+rise**2)/8  # cosine-weighted part of the sky below the horizon
    return 1-lost


TEXEL_MM = 15.625  # 64 texels to the metre, the density looks are compared at


LOOKS = (32,64,128,256,512)


def describe(luma, mm):
    """Log contrast per octave, None where the picture is too small or too coarse for it."""
    parts = split(luma,mm,LOOKS)
    return [round(float(np.log(parts[b].std()+1e-4)),3) if b in parts else None for b in LOOKS]


def unlike(a, b):
    """Difference in how contrast is spread over the octaves both have, not in its strength."""
    both = [(x,y) for x,y in zip(a,b) if x is not None and y is not None]
    if len(both)<2:
        return math.inf
    gap = np.array([x-y for x,y in both])
    return float(gap.std())


# Classes without scans of their own that share the build of one that has them.
SAME_BUILD = dict(iron='metal',steel='metal',copper='metal',bronze='metal',gold='metal',mud='dirt',roots='bark')
# Only for the finest grain, where any plausible texture beats none.
# Every bare metal scan is a ribbed sheet, which says nothing about its finish.
LOOKALIKE = dict({k:'painted_metal' for k in ('metal','iron','steel','copper','bronze','gold')},mud='dirt',roots='bark',glass='ceramic',crystal='ceramic',translucent='ceramic',ice='ceramic',vegetation='leather',
                 organic='leather',fur='fabric',unknown='concrete')


def prior(material, name=None, db=None):
    entry = (db or database())['classes'].get(material)
    return entry if name is None else entry and entry['properties'].get(name)


def joints(luma):
    """Long straight lines unlike both their sides, whether painted dark or light."""
    size = min(luma.shape)
    reach,side = int(np.clip(size//24,3,24)),int(np.clip(size//64,2,16))
    result = np.zeros_like(luma)
    for along,across in (((0,1),(1,0)),((1,0),(0,1))):
        line = np.mean([np.roll(luma,(along[0]*s,along[1]*s),(0,1)) for s in range(-reach,reach+1)],0)
        for d in (side,2*side):
            a,b = (line-np.roll(line,(s*d*across[0],s*d*across[1]),(0,1)) for s in (1,-1))
            result = np.maximum(result,np.where(a*b>0,np.minimum(abs(a),abs(b)),0))
    strongest = np.quantile(result,.985)
    t = np.clip((result/max(strongest,1e-6)-.3)/.55,0,1)
    return t*t*(3-2*t)*(strongest>.008)


RUGGED = ('stone','masonry','brick','dirt','sand','bark','snow')  # one substance, so its broad tones are shape
JOINTED = ('brick','masonry','ceramic')


def depths(material, descriptor=None, db=None):
    """Real depth per octave in mm, leaning towards the references that look alike."""
    db = db or database()
    material = SAME_BUILD.get(material,material)
    known = prior(material,'height_rms_mm',db)
    if not known:
        return {},[]
    middle = {int(k):v for k,v in known['value'].items()}
    rows = [e for e in db['entries'] if e['material']==material and 'height_rms_mm' in e and 'descriptor' in e]
    if descriptor is None or len(rows)<3 or not db.get('matching',{}).get('weight'):
        return middle,[]
    far = np.array([unlike(e['descriptor'],descriptor) for e in rows])
    if not np.isfinite(far).all():
        return middle,[]
    w = np.exp(-(far/max(np.median(far),1e-6))**2*2)
    w /= w.sum()
    lean = db['matching']['weight']
    result = {}
    for low,value in middle.items():
        have = [(math.log(max(e['height_rms_mm'][str(low)],1e-4)),v) for e,v in zip(rows,w) if str(low) in e['height_rms_mm']]
        if have:
            near = sum(a*v for a,v in have)/sum(v for _,v in have)
            value = math.exp(lean*near+(1-lean)*math.log(max(value,1e-4)))
        result[low] = value
    best = np.argsort(-w)[:3]
    return result,[dict(source=rows[i]['source'],id=rows[i]['id'],weight=round(float(w[i]),2)) for i in best]


USUAL = .06  # contrast (natural log) at which an octave earns its full real depth


def relief(rgb, mm, material, db=None):
    """Height in mm for a repeating picture of known class and size, and the references used.

    How deep each octave is comes from real samples, where it is high or low
    from the painting. On photographs brightness hardly follows height (see
    `height_from_luma`), but old artists painted light on the high parts and
    dark in the gaps. An octave that is flat in the picture stays flat.
    """
    db = db or database()
    luma = rgb@np.array([.2126,.7152,.0722])
    real,near = depths(material,describe(luma,mm),db)
    total = np.zeros_like(luma)
    if not real:
        return total,near
    follows = prior(SAME_BUILD.get(material,material),'height_from_luma',db)
    for low,part in split(np.log(luma+.08),mm).items():
        if low not in real:
            continue
        spread = max(part.std(),1e-6)
        part = part/spread
        part = 2.5*np.tanh(part/2.5)  # an outline is no canyon
        # Broad light and dark is mostly paint, dirt or two kinds of tile. It
        # counts only as far as height follows brightness on real samples.
        trust = 1 if low<128 or material in RUGGED else np.clip(follows['value'].get(str(low),0)/.3,.4,1)
        total += part*real[low]*min(1,spread/USUAL)*trust
    if material in JOINTED:
        sunk = joints(luma)
        if sunk.std()>.02:
            whole = math.sqrt(sum(v*v for v in real.values()))
            total = total*(1-.7*sunk)-2*whole*sunk
    return total-total.mean(),near


def plate(material, db=None):
    """Repeating microgeometry finer than a texel: slopes, roughness deviation and height in mm.

    Procedural. Its spectrum and lopsidedness follow the measured class.
    """
    material = LOOKALIKE.get(material,material)
    size,mm = PLATE_PIXELS,(PLATE_MM/PLATE_PIXELS,)*2
    # Many metal samples are ribbed sheets. The flat ones show the finish.
    side = 'low' if 'metal' in material else 'value'
    depth,skew = prior(material,'height_rms_mm',db)[side],prior(material,'height_skew',db)['value']
    grain = prior(material,'grain',db)['value']
    seed = int.from_bytes(material.encode()[:4].ljust(4),'little')
    noise = np.fft.fft2(np.random.default_rng(seed).standard_normal((size,size)))
    x,y,length = frequencies((size,size),mm)
    # Below 4 mm no reference is sharp enough, so the depth keeps falling as it did.
    known = {low:depth[str(low)] for low in (4,8,16) if str(low) in depth}
    # The finest octave carries the picture compression of the normal maps.
    known[4] = min(known.get(4,known[8]*.6),known[8]*.8)
    fall = np.clip(known[4]/max(known[8],1e-6),.3,.55)
    known.update({2:known[4]*fall,1:known[4]*fall**2})
    stretched = np.hypot(x*(1-grain),y/(1-grain)) if grain>.1 else length
    height = np.zeros((size,size))
    for low,rms in known.items():
        part = np.fft.ifft2(noise*octave(stretched,low)).real
        height += part*rms/max(part.std(),1e-9)
    whole = height.std()
    bend = np.clip(skew/6,-.25,.25)
    height = height/whole+bend*((height/whole)**2-1)
    height *= whole/height.std()
    return height-height.mean(),mm


SLOPE = .5  # slope at either end of the plate's red and green


def packed_plate(material, db=None):
    """Red and green: minus the slope. Blue: roughness, higher in the hollows. Alpha: pits."""
    height,mm = plate(material,db)
    dx,dy = slopes(height,mm)
    z = height/height.std()
    channels = [.5-dx/(2*SLOPE),.5-dy/(2*SLOPE),.5-z/8,(-z-1.5)/2]
    return np.rint(np.stack(channels,-1).clip(0,1)*255).astype('uint8')
