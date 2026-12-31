"""Offline reconstruction worker. No game installation or network needed."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
import hashlib
from io import BytesIO
import json
import os
from pathlib import Path
import re
import tempfile
import time
from uuid import uuid4

import numpy as np
import PIL
import scipy
from PIL import Image
from scipy import ndimage as ndi

import priors
from surfaces import reconstruct, name_evidence, lamps, CONVENTIONS, METALS, METAL_FAMILY, NAMES, CLEAR

PROFILES = {
    'legacy': dict(scale=1,intensity=.42,relief='none'),
    'enhanced': dict(scale=2,intensity=.7,relief='pom'),
    'maximum': dict(scale=4,intensity=1.,relief='pom'),
}
FORMATS = {'.dds','.tga','.bmp','.png','.jpg','.jpeg','.vbm'}
DEFAULTS = dict(tile=True,properties={},profile='enhanced',model=None,mask=None,
                emission=None,illumination=None,source_sha256=None,reviewed=False,
                convention='generic',refine=False,preview=True,tile_mm=None,exaggeration=None,limit=4096,**{'class':None})
ROLES = ('Base','Normal','Bent','ORMD','Effects','Direction')
HERE = Path(__file__).resolve().parent


def digest(b):
    return hashlib.sha256(b).hexdigest()


def canonical(obj):
    return json.dumps(obj,ensure_ascii=False,sort_keys=True,allow_nan=False).encode()


def atomic(path,data):
    temp = path.with_name('.'+uuid4().hex)
    temp.write_bytes(data)
    os.replace(temp,path)


def archive(root,data):
    sha = digest(data)
    path = root/'sources'/sha[:2]/sha
    path.parent.mkdir(parents=True,exist_ok=True)
    if not path.exists():
        tmp = path.with_name('.'+uuid4().hex)
        tmp.write_bytes(data)
        tmp.chmod(0o444)
        try:
            os.link(tmp,path)
        except FileExistsError:
            pass
        finally:
            tmp.unlink()
    if digest(path.read_bytes())!=sha:
        raise ValueError('source archive corrupted')
    return sha


def encode(x):
    return np.rint(x.clip(0,1)*255).astype('uint8')


def resize(array,scale,tile=False,nearest=False):
    if scale==1:
        return array
    h,w = array.shape[:2]
    pad = 4 if tile else 0
    if tile:
        array = np.pad(array,[(4,4),(4,4)]+[(0,0)]*(array.ndim-2),mode='wrap')
    im = Image.fromarray(array)
    im = im.resize((im.width*scale,im.height*scale),Image.Resampling.NEAREST if nearest else Image.Resampling.LANCZOS)
    return np.asarray(im.crop((pad*scale,pad*scale,(w+pad)*scale,(h+pad)*scale)))


@lru_cache(maxsize=1)
def session(path,sha):
    import onnxruntime as ort
    opts = ort.SessionOptions()
    opts.intra_op_num_threads = 2
    data = Path(path).read_bytes()
    if digest(data)!=sha:
        raise ValueError('model changed during batch')
    return ort.InferenceSession(data,opts,providers=['CPUExecutionProvider'])


def upscale(rgb,cfg):
    s = cfg['scale']
    ref = resize(encode(rgb),s,cfg['tile']).astype('f')/255
    if not cfg['model']:
        return ref
    # Accept detail residuals only. Tiled inference with a reflected/wrapped halo.
    model = session(cfg['model'],cfg['model_hash'])
    result = np.empty_like(ref)
    padded = np.pad(rgb,((16,16),(16,16),(0,0)),mode='wrap' if cfg['tile'] else 'reflect')
    h,w = rgb.shape[:2]
    for y in range(0,h,128):
        for x in range(0,w,128):
            block = padded[y:y+160,x:x+160]
            out = model.run(None,{model.get_inputs()[0].name:block.transpose(2,0,1)[None]})[0]
            if out.shape!=(1,3,block.shape[0]*s,block.shape[1]*s) or not np.isfinite(out).all():
                raise ValueError('unexpected ONNX scale, shape or values')
            result[y*s:(y+128)*s,x*s:(x+128)*s] = out[0,:,16*s:-16*s,16*s:-16*s].transpose(1,2,0)
    residual = result-ref
    high = residual-ndi.gaussian_filter(residual,(s,s,0),mode='wrap' if cfg['tile'] else 'nearest')
    return np.clip(ref+high.clip(-.035,.035)*cfg['intensity'],0,1)


def clean(rgb,edge,cfg,guides,fmt):
    if cfg['profile']=='legacy':
        return rgb
    if fmt in ('DDS','JPEG'):
        # Weak deblocking only on low-contrast codec boundaries.
        y,x = np.indices(rgb.shape[:2])
        n = 4 if fmt=='DDS' else 8
        boundary = (x%n==0)|(x%n==n-1)|(y%n==0)|(y%n==n-1)
        smooth = ndi.gaussian_filter(rgb,(.75,.75,0),mode='wrap' if cfg['tile'] else 'nearest')
        rgb = rgb+np.clip(smooth-rgb,-.012,.012)*(boundary & (edge<.045))[...,None]*cfg['intensity']
    if 'illumination' in guides:
        # Signed, reviewed incident light in stops, neutral = 128. Do not
        # infer low-frequency illumination from painted color alone.
        stops = (guides['illumination'].astype('f')-128)/128
        rgb = rgb*2**(-stops[...,None]*cfg['intensity']/2.2)
    return np.clip(rgb,0,1)


def preview(src,base,normal,orm):
    # CPU flat-swatch diagnostic, matched exposure, GGX + Schlick.
    def shade(color,n,rough,metal,ao):
        c = np.power(color,2.2)
        f0 = .04*(1-metal)+c*metal
        panels = []
        for light,tint in [((.15,-.3,.94),(1,1,1)),((.94,.1,.28),(1,.78,.55)),
                           ((-.65,.5,.57),(.55,.8,1))]:
            l = np.array(light,'f')
            h = l+[0,0,1]
            h /= np.linalg.norm(h)
            nl = (n@l)[...,None].clip(0,1)
            nv = n[...,2:].clip(.01,1)
            nh = (n@h)[...,None].clip(0,1)
            a2 = rough**4
            d = a2/(np.pi*(nh**2*(a2-1)+1)**2+1e-6)
            k = (rough+1)**2/8
            f = f0+(1-f0)*(1-h[2])**5
            spec = f*d/(4*(nv*(1-k)+k)*(nl*(1-k)+k))
            lit = c*ao*.16+((1-f)*(1-metal)*c+np.pi*spec)*nl*tint
            panels.append(encode(lit.clip(0,1)**(1/2.2)))
        return np.vstack(panels)
    sample = lambda x: np.asarray(Image.fromarray(encode(x)).resize((256,256))).astype('f')/255
    o = sample(orm)
    return (shade(sample(src),np.array([0,0,1]),.65,0,1),
            shade(sample(base),sample(normal)*2-1,o[...,1:2],o[...,2:3],o[...,:1]))


def validate_cfg(opts):
    cfg = {**DEFAULTS,**PROFILES[opts.get('profile','enhanced')],**opts}
    if set(cfg)-set(DEFAULTS)-set(PROFILES['legacy']):
        raise ValueError('unknown config fields')
    if cfg['scale'] not in (1,2,4,8) or not 0<=cfg['intensity']<=1 or cfg['relief'] not in ('none','pom','nanite'):
        raise ValueError('invalid scale/intensity/relief')
    for key in ('preview','reviewed','refine','tile'):
        if type(cfg[key]) is not bool:
            raise ValueError(key+' must be boolean')
    if cfg['tile_mm'] is not None and not 10<=cfg['tile_mm']<=1e5:
        raise ValueError('one repeat must cover 1 cm to 100 m')
    if cfg['exaggeration'] is not None and not 0<=cfg['exaggeration']<=20:
        raise ValueError('exaggeration must be 0 to 20')
    if cfg['class'] not in (None,*NAMES):
        raise ValueError('unknown material class')
    if cfg['convention'] not in CONVENTIONS:
        raise ValueError('unknown naming convention')
    if cfg['profile']=='legacy' and (cfg['scale']!=1 or cfg['model'] or cfg['relief']!='none'):
        raise ValueError('legacy keeps native size, no displacement or model')
    if cfg['model']:
        cfg['model_hash'] = file_hash(cfg['model'])
    return cfg


@lru_cache(maxsize=8)
def file_hash(path):
    return digest(Path(path).read_bytes())


def decode(raw):
    """Pillow image, or the only frame of a Red Faction VBM decoded as the game does."""
    if raw[:4]!=b'.vbm':
        return Image.open(BytesIO(raw))
    if len(raw)<32:
        raise ValueError('truncated VBM')
    _,w,h,fmt,_,frames,_ = np.frombuffer(raw,'<u4',7,4).tolist()
    if frames!=1:
        raise ValueError('animated VBM')
    if fmt>2 or not 0<w<=8192 or not 0<h<=8192 or len(raw)<32+w*h*2:
        raise ValueError('bad VBM header')
    v = np.frombuffer(raw,'<u2',w*h,32).reshape(h,w).astype(np.uint32)
    five = lambda x: (x&31)<<3|(x&31)>>2
    if fmt==0:
        rgba = five(v>>10),five(v>>5),five(v),np.where(v>>15,0,255)
    elif fmt==1:
        rgba = tuple((v>>i&15)*17 for i in (8,4,0,12))
    else:
        rgba = five(v>>11),(v>>5&63)<<2|(v>>5&63)>>4,five(v),np.full_like(v,255)
    im = Image.fromarray(np.stack(rgba,-1).astype(np.uint8))
    im.format = 'VBM'
    return im


def process(path,rel,root,opts):
    if path.stat().st_size>128*1024**2:
        raise ValueError('input exceeds 128 MiB')
    raw = path.read_bytes()
    sha = archive(root,raw)
    cfg = validate_cfg(opts)
    if cfg['source_sha256'] and sha!=cfg['source_sha256']:
        raise ValueError('override source hash mismatch')
    guides = {}
    for name in ('mask','illumination','emission'):
        if cfg[name]:
            data = Path(cfg[name]).read_bytes()
            cfg[name] = archive(root,data)
            with Image.open(BytesIO(data)) as im:
                if im.mode!='L':
                    raise ValueError('guides must be grayscale L8')
                guides[name] = np.array(im)
    identity = digest(canonical([sha,rel,cfg,np.__version__,PIL.__version__,scipy.__version__,file_hash(__file__),*(file_hash(str(p)) for p in (HERE/'surfaces.py',HERE/'priors.py',priors.DATABASE))]))
    dest = root/'sets'/identity
    if dest.exists():
        meta = json.loads((dest/'meta.json').read_bytes())
        required = {k+'.png' for k in ROLES+('Height','Displacement','Segments','Confidence')}
        if meta['id']!=identity or meta['source_sha256']!=sha or not required.issubset(meta['hashes']) or any(digest((dest/k).read_bytes())!=v for k,v in meta['hashes'].items()):
            raise ValueError('corrupt cache '+identity)
        return meta
    with decode(raw) as im:
        w,h = im.size
        fmt = im.format
        s = cfg['scale']
        if min(w,h)<3 or max(w,h)*s>min(8192,cfg['limit']) or w*h*s*s>16777216 or w*h>4194304:
            raise ValueError('resolution outside worker budget')
        if any(g.shape!=(h,w) for g in guides.values()) or getattr(im,'n_frames',1)!=1:
            raise ValueError('guide dimensions or frame count')
        rgba = np.array(im.convert('RGBA'),dtype='f')/255
    visible = rgba[...,3]>.01
    if not visible.any():
        raise ValueError('fully transparent source')
    maps,fields,edges,scaled = reconstruct(path.stem,rgba,cfg,guides)
    labels,confidence = maps['Segments'],maps['Confidence']
    counts = np.bincount(labels[visible],minlength=len(NAMES))
    dominant = NAMES[counts.argmax()]
    alpha = rgba[...,3]
    mode = 'opaque' if alpha.min()==1 else 'masked'
    if dominant in CLEAR and confidence[visible].mean()>.7:
        mode = 'glass'
    if mode!='opaque' or not cfg['tile'] or confidence[visible].mean()<.62:
        cfg['relief']='none'
    rgb = rgba[...,:3]
    base = upscale(clean(rgb,edges,cfg,guides,fmt),cfg)
    ref = resize(encode(rgb),s,cfg['tile']).astype('f')/255
    delta = np.abs(base-ref)
    if delta.mean()>.05 or delta.max()>.24:
        raise ValueError('palette safety limit exceeded')
    border = lambda x: float(max(np.abs(x[0]-x[-1]).mean(),np.abs(x[:,0]-x[:,-1]).mean()))
    if cfg['tile'] and border(base)>border(ref)+.03:
        raise ValueError('new wrap discontinuity')
    uncertain = float((confidence[visible]<.6).mean())
    flags = []
    if uncertain>.1 or confidence[visible].mean()<.7 or dominant=='unknown':
        flags.append('uncertain')
    if ((alpha>0)&(alpha<1)).any() and mode=='masked':
        flags.append('continuous alpha')
    shown = {n for n,v in zip(NAMES,counts) if v>visible.sum()*.08}
    if len(shown)>1 and not shown<=set(METAL_FAMILY):
        flags.append('mixed')  # rust and wear on metal are one surface
    if re.search(r'hud|logo|trim|atlas|icon|effect|sky|lightmap|font|sign|_mip',path.stem,re.I):
        flags.append('specialized')
    # A reviewer's explicit class settles these two.
    if not cfg['class']:
        if name_evidence(path.stem,cfg['convention'])[3]:
            flags.append('object')
        if lamps(rgba[...,:3])>.002:
            flags.append('possible light')
    meta = dict(id=identity,source=rel,source_sha256=sha,width=w,height=h,scale=s,
                profile=cfg['profile'],mode=mode,relief=cfg['relief'],tile=cfg['tile'],
                material=dominant,classes={k:int(n) for k,n in zip(NAMES,counts) if n},
                confidence=float(confidence[visible].mean()),uncertain=uncertain,flags=flags,
                eligible=bool(cfg['reviewed'] and cfg['source_sha256'] and not flags and mode=='opaque'),
                parameters={k:float(fields[k][visible].mean()) for k in ('coat','fuzz','absorption','film','specular')},
                emissive='emission' in guides,
                physical=scaled and {k:v for k,v in dict(scaled,tile_mm=cfg['tile_mm']).items() if k!='mm'},
                intensity=cfg['intensity'],palette_mae=float(delta.mean()),seam_before=border(ref),
                seam_after=border(base),roughness_std=float(maps['ORMD'][...,1].std()),recipe=cfg)
    with tempfile.TemporaryDirectory(dir=root) as temp:
        stage = Path(temp)/'output'
        stage.mkdir()
        a = resize(encode(alpha),s,cfg['tile'],True)
        Image.fromarray(np.dstack([encode(base),a])).save(stage/'Base.png')
        for k,v in maps.items():
            if k in ('Height','Displacement'):
                data = np.rint(v*65535).astype('uint16')
            else:
                data = v if k=='Segments' else encode(v)
            # Geometry stays at native texel density. Upsampling normals, IDs
            # and masks wastes memory and suggests nonexistent accuracy.
            Image.fromarray(data).save(stage/(k+'.png'))
        if cfg['preview']:
            Image.fromarray(encode(rgba)).save(stage/'Source.png')
            for title,view in zip(('Original','Reconstructed'),preview(rgb,base,maps['Normal'],maps['ORMD'])):
                Image.fromarray(view).save(stage/(title+'.png'))
        meta['hashes'] = {p.name:digest(p.read_bytes()) for p in sorted(stage.iterdir())}
        (stage/'meta.json').write_bytes(canonical(meta))
        stage.rename(dest)
    return meta


def inventory_config(project,table,profile,bind=False,census=None):
    # Reuse the archive precedence and eligibility decisions of the local RF
    # inventory. The source archive and file bytes are verified independently.
    translation = {'rock':'stone','bare_metal':'metal','ceramic_tile':'ceramic','dirt_soil':'dirt'}
    selected = {}
    skipped = {}
    with table.open(encoding='utf-8-sig') as handle:
        for row in csv.DictReader(handle,delimiter='\t'):
            path = (project/row['source_path']).resolve()
            name = row['logical_name'].lower()
            if row['eligible'].lower()!='true' or row['surface_role']!='seamless_surface':
                skipped[name]=row['skip_reason'] or 'specialized'
                continue
            if path.suffix.lower() not in FORMATS:
                skipped[name]='retain existing format path'
                continue
            if (path.name.lower()!=name or path.parent.name.lower()!=row['archive'].lower()
                    or row['frame_count']!='1' or row['has_alpha'].lower()!='false'
                    or row['usage']!='world' or row['tileable'].lower()!='true'
                    or not re.fullmatch('[0-9a-f]{64}',row['source_sha256'])):
                raise ValueError('inconsistent inventory entry '+name)
            rel = path.relative_to((project/'extractedvpp').resolve()).as_posix()
            if rel in selected:
                raise ValueError('duplicate inventory entry '+name)
            family = translation.get(row['material_type'],row['material_type'])
            if family not in NAMES:
                raise ValueError('unmapped inventory family '+family)
            entry = {'class':family,'source_sha256':row['source_sha256'],'refine':True,
                     # A middling claim is safe when it cannot create bare metal or glass.
                     'reviewed':bool(bind and (row['confidence']=='high'
                                or row['confidence']=='medium' and family not in METALS+CLEAR))}
            if family not in METALS:
                # The game's gloss for this picture, with its correction for worn
                # surfaces (docs/pbr_material_defects.md, section 2).
                band = (float(row['roughness_min'])+float(row['roughness_max']))/2
                entry['properties'] = {family:{'roughness':round(min(.7*band+.34,.95),3)}}
                if row['material_type']=='rock':
                    # The game keeps bare rock matte: any shine glares at low angles.
                    entry['properties'] = {family:{'roughness':.97,'specular':0.}}
            if census and name in census:
                entry['tile_mm'] = round(census[name]['tile_cm']*10,1)
            selected[rel] = entry
    return dict(defaults=dict(profile=profile,preview=False,convention='redfaction'),textures=selected,only_configured=True),skipped


def plates(root,materials):
    """Fine grain per class for close views, from the reference spectra."""
    found = {}
    for name in sorted(materials):
        # Same content under every class that shares it.
        data = BytesIO()
        Image.fromarray(packed_plate(priors.LOOKALIKE.get(name,name))).save(data,'PNG')
        found[name] = archive(root,data.getvalue())
    return found


@lru_cache(maxsize=None)
def packed_plate(name):
    return priors.packed_plate(name)


def batch(source,root,config,jobs=2):
    start = time.monotonic()
    source,root = source.resolve(),root.resolve()
    if source==root or source in root.parents or root in source.parents:
        raise ValueError('source and output must be disjoint')
    if not source.exists() or not 1<=jobs<=8:
        raise ValueError('invalid input or worker count')
    (root/'sets').mkdir(parents=True,exist_ok=True)
    files = [source] if source.is_file() else sorted(p for p in source.rglob('*')
             if p.is_file() and p.suffix.lower() in FORMATS and not p.name.startswith('.'))
    if config.get('only_configured'):
        files = [source/p for p in sorted(config['textures'])]
    def run(path):
        rel = path.name
        try:
            rel = path.name if source.is_file() else path.relative_to(source).as_posix()
            if not source.is_file() and source not in path.resolve().parents:
                raise ValueError('external symlink')
            return process(path,rel,root,{**config.get('defaults',{}),**config.get('textures',{}).get(rel,{})})
        except Exception as exc:
            return {'source':rel,'error':str(exc)}
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        rows = list(pool.map(run,files))
    good = [r for r in rows if 'error' not in r]
    errors = [r for r in rows if 'error' in r]
    report = dict(schema=1,sets=good,errors=errors,ids=NAMES,plates=plates(root,{r['material'] for r in good}),
                  references=file_hash(str(priors.DATABASE)),seconds=time.monotonic()-start)
    data = canonical(report)
    (root/'runs').mkdir(exist_ok=True)
    archive_path = root/'runs'/(digest(data)+'.json')
    atomic(archive_path,data)
    atomic(root/'report.json',data)
    if good and not errors:
        atomic(root/'current.json',data)
    print(f'{len(good)} sets, {len(errors)} errors, {sum(bool(r["flags"]) for r in good)} for review. {archive_path}')
    return report


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('input',type=Path)
    parser.add_argument('output',type=Path)
    parser.add_argument('--config',type=Path)
    parser.add_argument('--inventory',type=Path,help='UnrealRed StableMaterials inventory.tsv')
    parser.add_argument('--bind-inventory',action='store_true',help='allow high confidence pinned inventory entries for optional RF binding')
    parser.add_argument('--census',type=Path,help='census.json from launch-mac.sh census: real size of every texture')
    parser.add_argument('--exaggeration',type=float,help='times real depth; 1 is physical')
    parser.add_argument('--tile-mm',type=float,help='real size one repeat covers, when it is the same for all')
    parser.add_argument('--profile',choices=PROFILES)
    parser.add_argument('--convention',choices=CONVENTIONS)
    parser.add_argument('--material',choices=NAMES)
    parser.add_argument('--intensity',type=float)
    parser.add_argument('--jobs',type=int,default=2)
    parser.add_argument('--scale',type=int)
    parser.add_argument('--model')
    parser.add_argument('--relief',choices=['none','pom','nanite'])
    args = parser.parse_args()
    config = json.loads(args.config.read_bytes()) if args.config else {}
    if args.inventory:
        if args.config or args.material or args.input.name!='extractedvpp':
            parser.error('inventory mode requires extractedvpp and owns classification')
        config,skipped = inventory_config(args.input.parent,args.inventory,args.profile or 'legacy',args.bind_inventory,
                                          json.loads(args.census.read_text()) if args.census else None)
        print(f'{len(skipped)} specialized or unsupported entries retained in existing renderer')
    elif args.bind_inventory:
        parser.error('binding requires inventory')
    for key in ('profile','convention','intensity','scale','model','relief','material','tile_mm','exaggeration'):
        if getattr(args,key) is not None:
            config.setdefault('defaults',{})['class' if key=='material' else key]=getattr(args,key)
    report = batch(args.input,args.output,config,args.jobs)
    raise SystemExit(int(bool(report['errors']) or not report['sets']))
