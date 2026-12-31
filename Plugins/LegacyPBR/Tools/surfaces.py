"""Versioned, linear physical priors. Class IDs are stable mask indices."""
from dataclasses import dataclass, replace
import re
import numpy as np
from scipy import ndimage as ndi

import priors


@dataclass(frozen=True)
class Surface:
    roughness: float
    height: float
    metal: float = 0
    specular: float = .45  # UE normalized dielectric specular, F0 = .08 * value
    anisotropy: float = 0
    scatter: float = 0
    fuzz: float = 0
    absorption: float = .4
    coat: float = 0
    film: float = 0


# Paint, wood and fabric roughness and the specular of paint and wood come from
# the MERL BRDF Database (Matusik et al. 2003) through fit_merl.py. It holds no
# concrete, rock, brick, soil or rust; those and the metals are estimates.
TABLE = {
    'unknown': Surface(.67,.10),
    'stone': Surface(.76,.85), 'brick': Surface(.79,.91), 'plaster': Surface(.81,.26),
    'concrete': Surface(.73,.48), 'masonry': Surface(.77,.75),
    'wood': Surface(.51,.46,specular=.38,anisotropy=.34,absorption=.8),
    'bark': Surface(.82,.92,anisotropy=.24,absorption=.98),
    'roots': Surface(.81,.64,anisotropy=.21,absorption=.9),
    'vegetation': Surface(.54,.22,scatter=.7,absorption=.6),
    'iron': Surface(.47,.34,1), 'steel': Surface(.33,.21,1,anisotropy=.45),
    'bronze': Surface(.4,.33,1), 'copper': Surface(.32,.24,1),
    'gold': Surface(.23,.19,1), 'metal': Surface(.43,.23,1,anisotropy=.2),
    'leather': Surface(.52,.38,coat=.13), 'fabric': Surface(.89,.25,anisotropy=.21,fuzz=.5),
    'fur': Surface(.89,.47,anisotropy=.45,fuzz=.76),
    'organic': Surface(.52,.27,scatter=.57),
    'glass': Surface(.11,.025,specular=.51,absorption=.03),
    'crystal': Surface(.17,.19,specular=.66,film=.35),
    'ceramic': Surface(.36,.14,coat=.52),
    'translucent': Surface(.32,.11,scatter=.49),
    'dirt': Surface(.86,.7), 'sand': Surface(.81,.4), 'mud': Surface(.57,.52),
    'snow': Surface(.81,.46,scatter=.8), 'ice': Surface(.19,.23,specular=.27,scatter=.3),
    'painted_metal': Surface(.64,.2,specular=.31,coat=.12,absorption=.14),
    'constructed_solid': Surface(.69,.23), 'asphalt': Surface(.82,.38),
    'rusted_metal': Surface(.72,.43,absorption=.55), 'polished_stone': Surface(.31,.15,coat=.16),
}
NAMES = tuple(TABLE)
IDS = {k:i for i,k in enumerate(NAMES)}
# Whole words that name a material. They beat a naming convention's prefix.
ALIASES = dict(rock='stone', granite='stone', cobble='masonry', cinderblock='masonry',
               cement='concrete', timber='wood', plank='wood', root='roots',
               leaf='vegetation', grass='vegetation', veg='vegetation', plant='vegetation',
               brass='bronze', silver='metal', aluminum='metal', chrome='metal',
               carpet='fabric', rug='fabric', cloth='fabric', sandbag='fabric', skin='organic',
               pottery='ceramic', tile='ceramic', tiles='ceramic', soil='dirt', frost='ice',
               marble='polished_stone', stucco='plaster', drywall='plaster',
               rust='rusted_metal', rusted='rusted_metal', rusty='rusted_metal', road='asphalt')
# Long enough to be recognised inside a compound such as "castlebrick01".
COMPOUND = ('wood','iron','steel','glass','brick','carpet','leaf','plank','leather','marble',
            'concrete','cement','granite','plaster','stucco','cinderblock','sandbag','asphalt','chrome','rust')
# First name token -> family, per game. Weaker than a named material.
CONVENTIONS = {
    'generic': dict(mtl='painted_metal', metal='painted_metal', rck='stone', cem='concrete', gls='glass'),
    'redfaction': dict(mtl='painted_metal', metal='painted_metal', rck='stone', cem='concrete',
                       gls='glass', sld='constructed_solid', pls='plaster', ice='ice'),
}
# Pictures of things. Their maps would press lettering, lamps and dials into relief.
OBJECTS = ('sign','logo','arrow','poster','screen','monitor','keypad','button','switch','computer',
           'conpanel','console','instruct','hazard','warning','medbox','guardstation','neon','lite','light',
           'lamp','icon','hud','gauge','label','number','keyboard','window','grate','imaging')
FINISH = ('bare','raw','chrome','polished','brushed','galvanized','stainless')
METALS = ('metal','iron','steel','bronze','copper','gold')
METAL_FAMILY = METALS+('painted_metal','rusted_metal')
GRAIN = ('wood','bark','roots','fabric','fur','steel')
BLOCK = ('brick','masonry','stone','concrete')
# Native maps carry all their relief in the normal, with no parallax to help.
# Factors fitted to the relief UnrealRed derives from the same pictures.
STEEP = dict(concrete=4.5,rusted_metal=5,wood=5,metal=30)
ROCKY = ('stone','masonry','brick','dirt','bark')  # as rough when painted pale as when painted bold
IRON = .513  # mean reflectance of clean iron, refractiveindex.info
CLEAR = ('glass','translucent','crystal')


def properties(changes):
    table = TABLE.copy()
    for name, props in changes.items():
        if not all(0 <= v <= 1 for v in props.values()):
            raise ValueError('surface property outside [0,1]')
        table[name] = replace(table[name], **props)
    return {key:np.array([getattr(s,key) for s in table.values()],np.float32)
            for key in Surface.__annotations__}


def structure(rgb, blur, tile):
    # The principal axis of the RGB structure tensor responds to isoluminant edges.
    smooth = blur(rgb,.7)
    dx,dy = [(.5*(np.roll(smooth,-1,i)-np.roll(smooth,1,i))) for i in (1,0)]
    if not tile:
        dx,dy = np.gradient(smooth,axis=(1,0))
    def inner(x,y):
        return blur((x*y).sum(-1),1.5)
    xx,xy,yy = inner(dx,dx),inner(dx,dy),inner(dy,dy)
    angle = .5*np.arctan2(2*xy,xx-yy) + np.pi/2
    coherence = np.hypot(xx-yy,2*xy)/(xx+yy+.0001)
    edge = np.sqrt(xx+yy)
    return angle, coherence, edge


def rust(rgb):
    """Orange-brown texels. Yellow and red paint fall outside the hue range."""
    r,g,b = np.moveaxis(rgb,-1,0)
    ramp = lambda x,lo,hi: np.clip((x-lo)/(hi-lo),0,1)
    hue = ramp(r/np.maximum(g,.02),1.25,1.45)*ramp(2.9-r/np.maximum(g,.02),0,.4)*ramp(g/np.maximum(b,.02),1.05,1.25)
    return hue*ramp((r-b)/np.maximum(r,.2),.3,.5)*ramp(.75-r,0,.15)


def name_evidence(stem, convention='generic'):
    """Family from the file name: (class or None, strength, words, is an object)."""
    tokens = re.findall('[a-z]+',stem.lower())
    named = {ALIASES.get(t,t) for t in tokens} & set(NAMES)
    named |= {ALIASES.get(w,w) for w in COMPOUND if any(w in t for t in tokens)}
    prefix = CONVENTIONS[convention].get(tokens[0]) if tokens else None
    if 'metal' in tokens and 'metal' in named and not any(t in ('silver','aluminum','chrome') for t in tokens):
        named.discard('metal')  # the word says what is underneath, not the finish
        prefix = prefix or 'painted_metal'
    if named & set(METALS)-{'metal'}:
        named.discard('metal')
    if named & {'brick','masonry'}:
        named.discard('stone')
    if 'rusted_metal' in named:
        named -= set(METALS)
    painted = any(t.startswith('paint') for t in tokens)
    if painted and (named & set(METALS) or prefix=='painted_metal'):
        named = named-set(METALS)
        prefix = 'painted_metal'
    elif painted:
        return None,0,named,False
    thing = any(w in t for t in tokens for w in OBJECTS) or any(t in ('ui','door') and not prefix for t in tokens)
    if len(named)==1:
        return next(iter(named)),.86,named,thing
    if len(named)>1:
        return None,0,named,thing
    if prefix=='painted_metal' and any(w in tokens for w in FINISH):
        return 'metal',.8,named,thing
    return prefix,.8 if prefix else 0,named,thing


def lamps(rgb):
    """Share of the picture taken by compact glare on a dark surround."""
    y = rgb @ np.array([.2126,.7152,.0722],np.float32)
    if np.median(y)>.42:
        return 0.
    bright = ndi.binary_opening(rgb.max(-1)>.93,iterations=1)
    return float((bright & (y>.7)).mean())


def classify(stem, rgb, alpha, blur, props, cfg, guides):
    angle, direction, edge = structure(rgb,blur,cfg["tile"])
    smooth = blur(rgb,1.4)
    r,g,b = smooth.transpose(2,0,1)
    val = (r+g+b)/3
    chroma = smooth.max(-1)-smooth.min(-1)
    warm = np.clip((r-b)*4,0,1)
    green = np.clip(np.minimum(g-r,g-b)*9,0,1)
    texture = np.clip(edge*6,0,1)
    neutral = np.clip(1-chroma*5,0,1)
    family,strength,named,thing = name_evidence(stem,cfg.get('convention','generic'))
    if family and not cfg.get('class'):
        # One picture shows one family. The picture may weaken the name's
        # claim or show rust on metal, but texel noise never picks a material.
        saturation = float((chroma/np.maximum(smooth.max(-1),.2)).mean())
        doubt = 0
        if family in METALS and saturation>(.55 if family in ('bronze','copper','gold') else .22):
            family,doubt = 'painted_metal',.04
        elif family in ('stone','concrete','masonry','plaster') and saturation>.62 and warm.mean()<.3:
            doubt = .25
        elif family=='vegetation' and green.mean()<.12 or family=='wood' and warm.mean()<.12:
            doubt = .2
        elif family=='snow' and val.mean()<.5:
            doubt = .3
        elif family=='glass' and alpha.min()==1:
            doubt = .3  # an opaque picture of a window
        labels = np.full(val.shape,IDS[family],np.uint8)
        confidence = np.full(val.shape,strength-doubt,np.float32)
    else:
        # Scores are heuristic evidence, not calibrated probabilities. Color alone
        # must not turn paint into a conductor, glass, or a light source.
        cues = {
            'stone': .17+.21*texture+.11*neutral, 'wood': .08+.24*direction+.23*warm,
            'dirt': .1+.23*warm+.12*texture, 'vegetation': .12+.61*green,
            'snow': .08+.4*neutral*val**4, 'metal': .06+.26*neutral+.12*direction,
            'glass': .04+.38*(1-alpha), 'brick': .08+.28*warm+.14*texture,
            'fabric': .12+.19*texture+.07*direction, 'sand': .1+.28*warm*val,
        }
        best = np.zeros_like(val)
        second = best.copy()
        labels = np.zeros(val.shape,np.uint8)
        for name in NAMES[1:]:
            s = cues.get(name,.26)
            if name in named:
                s = .61+.5*s
            elif np.isscalar(s):
                continue
            labels = np.where(s>best,np.uint8(IDS[name]),labels)
            second = np.maximum(second,np.minimum(best,s))
            best = np.maximum(s,best)
        confidence = np.clip(.7*best+.62*(best-second),0,.94).astype(np.float32)
        labels[confidence<.35] = 0
        weak = np.isin(labels,[IDS[k] for k in ('metal','glass') if k not in named])
        confidence[weak] *= .5
    if cfg.get('class'):
        labels.fill(IDS[cfg['class']])
        confidence.fill(1)
    if (not cfg.get('class') or cfg.get('refine')) and NAMES[labels.flat[0]] in ('metal','iron','steel','painted_metal'):
        labels[(blur(rust(rgb),1.)>.5) & np.isin(labels,[IDS[k] for k in METAL_FAMILY])] = IDS['rusted_metal']
    if 'mask' in guides:
        ids = guides['mask']
        selected = ids!=255
        if np.any(ids[selected]>=len(NAMES)):
            raise ValueError('bad segmentation ID')
        labels[selected] = ids[selected]
        confidence[selected] = 1
    confidence[labels==0] = 0
    fields = {k:v[labels] for k,v in props.items()}
    fields['metal'][confidence<.72] = 0
    return labels,confidence,fields,angle,direction,edge


def physical(rgb,a,labels,blur,cfg):
    """Height in mm from the reference database, or None when the real size is unknown."""
    if not cfg['tile_mm'] or not cfg['tile'] or a.min()<1:
        return None
    texel = cfg['tile_mm']/np.sqrt(labels.size)
    share = np.bincount(labels.ravel(),minlength=len(NAMES))/labels.size
    total,spread,near = np.zeros(labels.shape),0,{}
    for i in np.flatnonzero(share>.05):
        height,like = priors.relief(rgb.astype('f8'),(texel,texel),NAMES[i])
        weight = 1 if share[i]>.95 else blur((labels==i).astype('f8'),2)
        total += height*weight
        known = priors.prior(NAMES[i],'roughness_std')
        spread += share[i]*(known['value'] if known else .05)
        if like:
            near[NAMES[i]] = like
    if total.std()<1e-4:
        return None  # nothing known about these classes, or nothing painted
    # A few extreme texels must not flatten everyone else's share of the range.
    reach = float(np.quantile(abs(total-np.median(total)),.998))
    total = reach*np.tanh((total-np.median(total))/reach)
    return dict(mm=total,texel_mm=texel,relief_mm=2.02*reach,roughness_std=spread,references=near)


def optics(f,labels,rgb,cfg,guides):
    """Measured reflectance. The native profile keeps the values tuned in the game."""
    if cfg['profile']=='legacy':
        return
    for i in np.unique(labels):
        name,here = NAMES[i],labels==i
        own = cfg['properties'].get(name,{})
        f0,rough = priors.prior(name,'f0'),priors.prior(name,'roughness')
        if f0 and 'specular' not in own:
            f['specular'][here] += f0['confidence']*(min(f0['value']/.08,1)-f['specular'][here])
        if rough and 'roughness' not in own:
            f['roughness'][here] += rough['confidence']*(rough['value']-f['roughness'][here])
        if name in METALS and 'mask' not in guides:  # a reviewer's mask is final
            # A picture darker than clean iron cannot be all bare metal.
            f['metal'][here] *= np.clip(((rgb[here]**2.2).mean()/IRON),.3,1)


def reconstruct(stem,rgba,cfg,guides):
    rgb,a = rgba[...,:3],rgba[...,3]
    mode = 'wrap' if cfg['tile'] else 'nearest'
    def blur(x,s):
        return ndi.gaussian_filter(x,(s,s)+(0,)*(x.ndim-2),mode=mode)
    def shift(x,i,j):
        return ndi.shift(x,(i,j),order=0,mode='grid-wrap' if cfg['tile'] else 'nearest')
    # Fill hidden texels only for derivative computation.
    if (a==0).any() and (a>0).any():
        rgb = rgb[tuple(ndi.distance_transform_edt(a==0,return_indices=True,return_distances=False))]
    labels,confidence,f,angle,direction,edge = classify(
        stem,rgb,a,blur,properties(cfg['properties']),cfg,guides)
    scaled = physical(rgb,a,labels,blur,cfg)
    optics(f,labels,rgb,cfg,guides)
    strength = cfg['intensity']*np.where(confidence<.6,.17,1)*a
    y = rgb @ np.array([.2126,.7152,.0722],np.float32)
    local = blur(y,2.5)
    detail = y-local
    chroma = rgb.max(-1)-rgb.min(-1)
    ridge = (chroma-blur(chroma,3))*.8 + (edge-blur(edge,2))*.72
    mortar = np.clip((blur(y,4)-blur(y,.7))*5,0,1)
    grain = np.isin(labels,[IDS[k] for k in GRAIN])
    block = np.isin(labels,[IDS[k] for k in BLOCK])
    relief = detail*.52+ridge
    relief = np.where(block,relief-.27*mortar,relief)
    relief = np.where(grain,relief*(.45+direction)+.3*(y-blur(y,.65)),relief)
    relief = np.where(f['metal']>.5,ridge*.7-.15*mortar,relief)
    height = .5+np.clip(blur(relief,.68)*strength*f['height'],-.32,.32)
    painted = height
    if scaled:
        height = .5+scaled['mm']/scaled['relief_mm']
    # Damped displacement at atlas borders, cutouts and class transitions.
    border = (a<.99) | (ndi.maximum_filter(labels,3,mode=mode)!=ndi.minimum_filter(labels,3,mode=mode))
    if not cfg['tile']:
        border[[0,-1],:] = border[:,[0,-1]] = True
    safe = np.clip(1-blur(border.astype('f'),1.2)*3,0,1)
    disp = .5+(height-.5)*safe*(~border)
    def norm(x,y):
        v = np.stack([x,y,np.ones_like(x)],-1).astype('f4')
        return .5+.5*v/np.linalg.norm(v,axis=-1,keepdims=True)
    dx,dy = [(shift(painted,*d)-shift(painted,-d[0],-d[1]))*2 for d in ((0,1),(1,0))]
    if cfg['profile']=='legacy':
        gain = np.array([STEEP.get(k,17) for k in NAMES],np.float32)[labels]
        rocky = np.isin(labels,[IDS[k] for k in ROCKY])
        if rocky.any():
            usual = np.sqrt((dx**2+dy**2)[rocky].mean())
            gain[rocky] = min(1.4*cfg['intensity']/max(usual,1e-5),30)
        gain = gain/(1+gain*np.hypot(dx,dy)/3)  # no seam is a cliff
        dx,dy = dx*gain,dy*gain
        # Old steel under a film of dirt is only partly a mirror. A full
        # conductor turns black in rooms with nothing to reflect.
        f['metal'] = f['metal']*.3
    elif cfg['convention']=='redfaction' and 'mask' not in guides:
        # The same rooms turn its chrome black in the richer profiles too.
        f['metal'] = np.minimum(f['metal'],.3)
    if scaled:
        # True slopes of the true heights: light, parallax and displacement agree.
        x,y_ = (-v for v in priors.slopes(scaled['mm'],(scaled['texel_mm'],)*2))
        real = np.sqrt((x**2+y_**2).mean())
        more = cfg['exaggeration']
        if more is None:
            # The game's look is several times steeper than real walls. The
            # native profile keeps that strength and takes only the shape.
            more = float(np.clip(np.sqrt((dx**2+dy**2).mean())/max(real,1e-6),1,20)) if cfg['profile']=='legacy' else 1.
        steep = 1+more*np.hypot(x,y_)/3
        dx,dy = more*x/steep,more*y_/steep
        scaled.update(exaggeration=round(more,2),relief_mm=scaled['relief_mm']*more,mm=scaled['mm']*more)
    normal = norm(dx,dy)
    bx,by,occ = 0,0,0
    for i,j in ((0,1),(1,1),(1,0),(1,-1),(0,-1),(-1,-1),(-1,0),(-1,1)):
        horizon = np.maximum.reduce([(shift(height,i*d,j*d)-height)*(4/(d*np.hypot(i,j)))
                                    for d in (1,2,4,8)]).clip(0,1)
        occ += horizon/8
        bx,by = bx+j*horizon/4,by+i*horizon/4
    if scaled:
        occ = 1-priors.occlusion(scaled['mm'],(scaled['texel_mm'],)*2)
    cavity = np.clip(occ*3+(.5-height)*2,0,1)
    wear = np.clip((height-.5)*4+edge*1.8,0,1)
    change = strength*(.15*cavity-.13*wear+.32*(local-y))
    if scaled and scaled['roughness_std']:
        # Real samples of the class say how much roughness may wander.
        change *= min(1,scaled['roughness_std']/max(change.std(),1e-6))
    rough = np.clip(f['roughness']+change,.07,.98)
    emission = guides.get('emission',np.zeros_like(a))/255
    maps = dict(Normal=normal,Bent=norm(bx,by),
                ORMD=np.stack([1-occ,rough,f['metal'],disp],-1),
                Effects=np.stack([f['specular'],f['anisotropy']*direction,f['scatter'],emission],-1),
                Direction=np.stack([.5+.5*np.cos(angle),.5+.5*np.sin(angle),cavity,wear],-1),
                Segments=labels,Confidence=confidence,Height=height,Displacement=disp)
    return maps,f,edge,scaled
