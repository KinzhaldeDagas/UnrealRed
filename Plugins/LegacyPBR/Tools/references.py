"""Local reference database of real materials, with sources, licences and confidence.

  plan  <cache>          list what would be fetched, with sizes, licences and authors
  fetch <cache>          download the planned files and verify size and MD5
  matsynth <cache>       read only the metadata column of MatSynth (needs pyarrow)
  build <cache> <out>    measure them and write the compact database

Pictures stay in the cache. The database holds numbers and attribution only.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
import hashlib
import http.client
import io
import json
from pathlib import Path
import re
import ssl
import time
import urllib.parse
import urllib.request
import zipfile

from priors import BANDS

AGENT = 'LegacyPBR-references/1.0'
SOURCES = {
    'polyhaven': dict(name='Poly Haven',url='https://polyhaven.com/textures',license='CC0-1.0'),
    'ambientcg': dict(name='ambientCG',url='https://ambientcg.com/',license='CC0-1.0'),
    'refractiveindex': dict(name='refractiveindex.info database, M. N. Polyanskiy',url='https://refractiveindex.info/',license='CC0-1.0',
                            cite='M. N. Polyanskiy, Refractiveindex.info database of optical constants, Scientific Data 11, 94 (2024), doi:10.1038/s41597-023-02898-2'),
    'matsynth': dict(name='MatSynth, G. Vecchio and V. Deschaintre',url='https://huggingface.co/datasets/gvecchio/MatSynth',license='per material',
                     cite='G. Vecchio, V. Deschaintre, MatSynth: A Modern PBR Materials Dataset, CVPR 2024, arXiv:2401.06056'),
    'merl': dict(name='MERL BRDF Database',url='https://doi.org/10.5281/zenodo.8101681',license='CC-BY-SA-4.0',
                 cite='W. Matusik, H. Pfister, M. Brand, L. McMillan, A Data-Driven Reflectance Model, ACM TOG 22(3), 2003'),
}
# Class -> (category pattern, words that must appear, words that must not, how many)
POLYHAVEN = {
    'concrete': (r'Concrete/Cast Walls & Floors/(Bare Cast|Trowel|Board-Form)','','moss|painted',8),
    'plaster': (r'Plaster & Stucco/Bare Plaster','','moss|brick',6),
    'constructed_solid': (r'Facade Panels|Cast Walls & Floors/Painted Concrete|Painted Plaster','','moss|brick',6),
    'stone': (r'Stone/Rock & Cliffs','','moss|snow',8),
    'masonry': (r'Concrete Block \(CMU\)|Ashlar|Fortress','','moss',6),
    'brick': (r'Clay Brick/Running-Bond','','moss|painted|plaster',6),
    'ceramic': (r'Ceramic/(Glazed|Quarry|Terrazzo & Mosaic)','','',6),
    'polished_stone': (r'Slabs & Tiles/(Marble|Granite|Polished)','','',6),
    'rusted_metal': (r'^Metal','rust','grat',6),
    'painted_metal': (r'^Metal','paint','grat',6),
    'metal': (r'^Metal','','rust|paint|grat',6),
    'wood': (r'Boards & Planks/(Weathered|Raw|Finished)','','moss',6),
    'dirt': (r'Soil & Mud/(Bare|Compacted)','','grass',5),
    'asphalt': (r'Asphalt/(Worn|Fresh|Cracked)','','',4),
    'sand': (r'Terrain/Sand','','',3),
    'bark': (r'Wood/Bark','','moss',3),
    'fabric': (r'Textiles & Leather/(Woven|Sackcloth|Denim)','','',4),
    'leather': (r'Textiles & Leather/Leather','','',2),
    'snow': (r'Terrain/Snow','','',2),
}
AMBIENTCG = {  # categories where Poly Haven is thin; most have no stated size
    'metal': (r'^Metal\b(?! (Walkway|Plates))','','rust|paint|gold|foil',8), 'painted_metal': (r'^(Painted Metal|Metal)$','paint','',6),
    'rusted_metal': (r'^(Rust|Metal|Corrugated Steel)$','rust','',6), 'constructed_solid': (r'^(Office Ceiling|Plastic|Rubber)$','','',4),
    'ceramic': (r'^Tiles$','','',4), 'stone': (r'^Rock$','','moss',4), 'concrete': (r'^Concrete$','','',4),
}
OPTICS = {  # what a bare surface is made of
    'iron': 'main/Fe/nk/Johnson', 'chromium': 'main/Cr/nk/Johnson', 'nickel': 'main/Ni/nk/Johnson',
    'copper': 'main/Cu/nk/Johnson', 'gold': 'main/Au/nk/Johnson', 'aluminium': 'main/Al/nk/Rakic',
    'zinc': 'main/Zn/nk/Werner', 'quartz': 'main/SiO2/nk/Malitson', 'calcite': 'main/CaCO3/nk/Ghosh-o',
    'water': 'main/H2O/nk/Hale', 'haematite': 'main/Fe2O3/nk/Querry-o',
    'polystyrene': 'organic/(C8H8)n - polystyrene/nk/Sultanova', 'soda-lime glass': 'glass/misc/soda-lime/nk/Rubin-clear',
}
RII = 'https://raw.githubusercontent.com/polyanskiy/refractiveindex.info-database/main/database/data/'


def trust():
    """Verified TLS. Some Python installs ship no certificates, so use the system's."""
    context = ssl.create_default_context()
    if not context.cert_store_stats()['x509_ca']:
        context.load_verify_locations('/etc/ssl/cert.pem')
    return context


TLS = trust()


def ask(url,headers=(),method='GET',tries=6):
    """Body, headers and final address. Busy or dropped connections are retried."""
    for attempt in range(tries):
        try:
            request = urllib.request.Request(url,headers={'User-Agent':AGENT,**dict(headers)},method=method)
            with urllib.request.urlopen(request,timeout=60,context=TLS) as r:
                return r.read(),r.headers,r.url,r.status
        except (OSError,http.client.HTTPException) as error:
            code = getattr(error,'code',None)
            if attempt==tries-1 or code and code not in (429,500,502,503,504):
                raise
            time.sleep(2**attempt)


def get(url):
    return ask(url)[0]


def pick(items,rules):
    """Most used first, one class per item, spread over the categories that match."""
    taken = set()
    for name,(category,need,avoid,count) in rules.items():
        found = [i for i in items if i['id'] not in taken and re.search(category,i['category'])
                 and (not need or re.search(need,i['words'])) and not (avoid and re.search(avoid,i['words']))]
        for i in sorted(found,key=lambda i:(i['size_mm'] is None,-i['uses']))[:count]:
            taken.add(i['id'])
            yield name,i


def plan(cache):
    rows = []
    haven = [dict(id=k,category=v['category'],words=' '.join([k,*v['tags'],*v['categories']]).lower(),uses=v['download_count'],
                  size_mm=v['dimensions'],authors=sorted(v['authors'])) for k,v in json.loads(get('https://api.polyhaven.com/assets?t=textures')).items()]
    def files(pair):
        name,i = pair
        f = json.loads(get('https://api.polyhaven.com/files/'+i['id']))
        want = {'color':('Diffuse','jpg'),'normal':('nor_gl','jpg'),'rough':('Rough','jpg'),'height':('Displacement','png'),
                'ao':('AO','jpg'),'metal':('Metal','jpg')}
        got = {r:f[m]['1k'][e] for r,(m,e) in want.items() if m in f and e in f[m].get('1k',{})}
        if not {'color','normal','rough','height'}<=set(got):
            return None
        return dict(source='polyhaven',id=i['id'],material=name,category=i['category'],authors=i['authors'],license='CC0-1.0',
                    page='https://polyhaven.com/a/'+i['id'],size_mm=[round(x,1) for x in i['size_mm'][:2]],method='photographic scan',
                    files={r:dict(url=v['url'],bytes=v['size'],md5=v['md5']) for r,v in got.items()})
    with ThreadPoolExecutor(4) as pool:
        rows += [r for r in pool.map(files,pick(haven,POLYHAVEN)) if r]
    ambient,offset = [],0
    while True:
        page = json.loads(get(f'https://ambientcg.com/api/v2/full_json?type=Material&limit=100&offset={offset}&sort=Popular&include=dimensionsData,displayData,tagData,downloadData'))['foundAssets']
        for a in page:
            # Empty containers arrive as lists.
            zips = [d for d in (((a.get('downloadFolders') or {}).get('default') or {}).get('downloadFiletypeCategories') or {}).get('zip',{}).get('downloads',[]) if d['attribute']=='1K-JPG']
            if zips:
                ambient.append(dict(id=a['assetId'],category=a['displayCategory'],words=' '.join(a['tags']).lower(),uses=a['downloadCount'],
                                    size_mm=[a['dimensionX']*10,a['dimensionY']*10] if a['dimensionX'] and a['dimensionY'] else None,method=a['creationMethod'],zip=zips[0]))
        offset += 100
        if len(page)<100:
            break
    for name,i in pick(ambient,AMBIENTCG):
        rows.append(dict(source='ambientcg',id=i['id'],material=name,category=i['category'],authors=['Lennart Demes'],license='CC0-1.0',
                         page='https://ambientcg.com/a/'+i['id'],size_mm=i['size_mm'],method=i['method'],
                         files={'zip':dict(url=i['zip']['downloadLink'],bytes=i['zip']['size'],md5=None)}))
    for name,path in OPTICS.items():
        rows.append(dict(source='refractiveindex',id=name,material=None,authors=[path.split('/')[-1]],license='CC0-1.0',method='measured',size_mm=None,
                         page='https://refractiveindex.info/',files={'yml':dict(url=RII+urllib.request.quote(path)+'.yml',bytes=None,md5=None)}))
    cache.mkdir(parents=True,exist_ok=True)
    (cache/'plan.json').write_text(json.dumps(rows,indent=1))
    for source in dict.fromkeys(r['source'] for r in rows):
        mine = [r for r in rows if r['source']==source]
        print(f"{source}: {len(mine)} entries, {sum(len(r['files']) for r in mine)} files, "
              f"{sum(f['bytes'] or 0 for r in mine for f in r['files'].values())/1e6:.0f} MB, {sum(bool(r['size_mm']) for r in mine)} with a real size")
    return rows


def fetch(cache):
    """Every file is checked before it takes its final name, so a rerun only gets what is missing."""
    jobs = [(cache/r['source']/r['id']/(role+Path(urllib.parse.urlparse(f['url']).path).suffix if role!='zip' else 'maps.zip'),f)
            for r in json.loads((cache/'plan.json').read_text()) for role,f in r['files'].items()]
    def one(job):
        path,f = job
        if path.exists():
            return 0
        data = get(f['url'])
        if f['bytes'] and len(data)!=f['bytes'] or f['md5'] and hashlib.md5(data).hexdigest()!=f['md5']:
            return f'{path.parent.name}/{path.name}: size or MD5 differs from the listing'
        path.parent.mkdir(parents=True,exist_ok=True)
        part = path.with_name('.part-'+path.name)
        part.write_bytes(data)
        part.replace(path)
        return len(data)
    def safe(job):
        try:
            return one(job)
        except Exception as error:
            return f'{job[0].parent.name}/{job[0].name}: {error}'
    with ThreadPoolExecutor(6) as pool:
        results = list(pool.map(safe,jobs))
    bad = [x for x in results if isinstance(x,str)]
    print(f'{len(jobs)} files, {sum(x for x in results if not isinstance(x,str))/1e6:.0f} MB new, {len(bad)} problems')
    for line in bad:
        print(' ',line)
    return not bad


class Remote(io.RawIOBase):
    """Read-only file over HTTP ranges, so a column can be read without its neighbours."""
    total = 0
    def __init__(self,url):
        self.url,self.at = url,0
        _,headers,self.url,_ = ask(url,method='HEAD')
        self.size = int(headers['Content-Length'])
    def readable(self): return True
    def seekable(self): return True
    def tell(self): return self.at
    def seek(self,offset,whence=0):
        self.at = offset+(0,self.at,self.size)[whence]
        return self.at
    def read(self,n=-1):
        n = self.size-self.at if n<0 else min(n,self.size-self.at)
        if n<=0:
            return b''
        Remote.total += n
        if Remote.total>200e6:
            raise RuntimeError('MatSynth metadata budget of 200 MB used up')
        data,_,_,status = ask(self.url,{'Range':f'bytes={self.at}-{self.at+n-1}'})
        if status!=206:
            raise RuntimeError('server ignored the range')
        self.at += len(data)
        return data
    def readinto(self,b):
        data = self.read(len(b))
        b[:len(data)] = data
        return len(data)


def matsynth(cache):
    import pyarrow.parquet as pq
    base = 'https://huggingface.co/datasets/gvecchio/MatSynth/resolve/main/'
    info = json.loads(get('https://huggingface.co/api/datasets/gvecchio/MatSynth'))
    shards = [x['rfilename'] for x in info['siblings'] if x['rfilename'].endswith('.parquet')]
    done = cache/'matsynth'/'rows'
    done.mkdir(parents=True,exist_ok=True)
    def one(shard):
        out = done/(Path(shard).stem+'.json')
        if not out.exists():
            table = pq.ParquetFile(Remote(base+shard),pre_buffer=False).read(columns=['name','category','metadata'],use_threads=False).to_pylist()
            out.write_text(json.dumps(table,default=str))
        return json.loads(out.read_text())
    with ThreadPoolExecutor(4) as pool:
        rows = [r for part in pool.map(one,shards) for r in part]
    (cache/'matsynth'/'metadata.json').write_text(json.dumps(dict(revision=info.get('sha'),rows=rows)))
    print(f'{len(rows)} MatSynth materials, {Remote.total/1e6:.1f} MB read from {len(shards)} files')


KINDS = {  # how a value came about, and how far to trust one such sample
    'measured': 1., 'scan': .75, 'approximated': .5, 'procedural': .3,
}
METHODS = {'photographic scan':'scan','PBRPhotogrammetry':'scan','PBRMultiAngle':'scan','PBRApproximated':'approximated','PBRProcedural':'procedural'}
COMPOSITION = {  # mineral or binder that sets the reflectance of a clean surface
    'concrete':('quartz','calcite'),'plaster':('calcite',),'stone':('quartz','calcite'),'brick':('quartz',),'masonry':('quartz','calcite'),
    'sand':('quartz',),'dirt':('quartz',),'asphalt':('quartz',),'polished_stone':('calcite','quartz'),'ceramic':('soda-lime glass',),
    'glass':('soda-lime glass',),'constructed_solid':('polystyrene',),'ice':('water',),'snow':('water',),
}
METALS = {'metal':'iron','iron':'iron','steel':'chromium','copper':'copper','gold':'gold','bronze':'copper'}


def blocks(text):
    """The DATA list of a refractiveindex.info file: a type and its numbers. Nothing else is needed."""
    found,inside,table = [],False,False
    for line in text.splitlines():
        if line and not line[0].isspace() and line[0]!='-':
            inside,table = line.startswith('DATA'),False
            continue
        if not inside:
            continue
        key,_,value = line.strip().removeprefix('- ').partition(':')
        value = value.strip().strip('"\'')
        if key=='type':
            found.append(dict(type=value,rows=[])); table = False
        elif key=='coefficients':
            found[-1]['coefficients'] = [float(v) for v in value.split()]; table = False
        elif key=='data':
            table = True
        elif table and line.strip() and ':' not in line:
            found[-1]['rows'].append([float(v) for v in line.split()])
        else:
            table = False
    return found


def optics(path):
    """n, k and reflectance at normal incidence, at the wavelengths of the sRGB primaries."""
    import numpy as np
    at = np.array([.612,.549,.464])  # um, red, green and blue
    n = k = None
    for part in blocks(path.read_text()):
        kind = part['type']
        if kind.startswith('tabulated'):
            t = np.array(part['rows'])
            if t[0,0]>at.min()+.02 or t[-1,0]<at.max()-.02:
                continue
            columns = kind.split()[1]
            if 'n' in columns: n = np.interp(at,t[:,0],t[:,1])
            if 'k' in columns: k = np.interp(at,t[:,0],t[:,-1])
        elif kind in ('formula 1','formula 2'):
            c = part['coefficients']
            n = np.sqrt(1+c[0]+sum(b*at**2/(at**2-(e**2 if kind=='formula 1' else e)) for b,e in zip(c[1::2],c[2::2])))
        elif kind=='formula 5':
            c = part['coefficients']
            n = c[0]+sum(b*at**e for b,e in zip(c[1::2],c[2::2]))
        elif kind=='formula 3':
            c = part['coefficients']
            n = np.sqrt(c[0]+sum(b*at**e for b,e in zip(c[1::2],c[2::2])))
    if n is None:
        raise ValueError('no visible refractive index in '+path.name)
    k = np.zeros(3) if k is None else k
    return n,k,((n-1)**2+k**2)/((n+1)**2+k**2)


def picture(path,mode):
    import numpy as np
    from PIL import Image
    with Image.open(path) as im:
        if mode=='height':
            a = np.asarray(im)
            top = 255 if a.dtype==np.uint8 else 65535
            a = a.astype('f8')/top
            return a[...,0] if a.ndim==3 else a
        return np.asarray(im.convert(mode)).astype('f8')/255


def measure(job):
    """Numbers for one reference. Its normals say how deep its height map really is."""
    import numpy as np
    from scipy import ndimage as ndi
    import priors
    row,folder = job
    out = {k:row[k] for k in ('source','id','material','page','license','authors','size_mm')}
    out['kind'] = METHODS[row['method']]
    if row['source']=='ambientcg':
        with zipfile.ZipFile(folder/'maps.zip') as z:
            names = {role:next((n for n in z.namelist() if n.endswith(end)),None) for role,end in
                     dict(color='_Color.jpg',normal='_NormalGL.jpg',rough='_Roughness.jpg',height='_Displacement.jpg',metal='_Metalness.jpg').items()}
            files = {role:io.BytesIO(z.read(n)) for role,n in names.items() if n}
    else:
        files = {p.stem:p for p in folder.iterdir() if not p.name.startswith('.')}
    color,rough = picture(files['color'],'RGB'),picture(files['rough'],'L')
    luma = color@np.array([.2126,.7152,.0722])
    out.update(roughness=round(float(rough.mean()),4),roughness_std=round(float(rough.std()),4),
               metal=round(float(picture(files['metal'],'L').mean()),3) if 'metal' in files else 0.,
               luma=round(float(luma.mean()),3))
    if not row['size_mm'] or 'height' not in files:
        return out
    height,normal = picture(files['height'],'height'),picture(files['normal'],'RGB')*2-1
    if height.shape!=luma.shape:
        return out
    mm = row['size_mm'][1]/height.shape[0],row['size_mm'][0]/height.shape[1]
    soft = lambda a: ndi.gaussian_filter(a,2,mode='wrap')
    z = np.maximum(normal[...,2],.1)
    want = np.stack([soft(-normal[...,0]/z),soft(normal[...,1]/z)])  # +y is up in the file, rows go down
    want -= want.mean((1,2),keepdims=True)
    have = np.stack(priors.slopes(soft(height),mm))
    scale = (want*have).sum()/max((have**2).sum(),1e-12)
    fit = (want*have).sum()/max(np.sqrt((want**2).sum()*(have**2).sum()),1e-12)
    # Slopes hold the fine shape, the height map the broad one. A flat or
    # unrelated height map leaves the slopes alone to speak, up to 256 mm.
    sharp = np.stack([-normal[...,0]/z,normal[...,1]/z])
    sharp -= sharp.mean((1,2),keepdims=True)
    fine = priors.split(priors.integrate(*sharp,mm),mm)
    if fit>=.6 and scale>0:
        broad = priors.split((height-height.mean())*scale,mm)
        parts = {b:fine[b] if b<=64 else broad[b] for b in fine}
        out.update(depth_mm=round(float(scale),2),depth_fit=round(float(fit),3),height_from='height scaled to normals')
    else:
        parts = {b:v for b,v in fine.items() if b<=256}
        out.update(depth_fit=round(float(fit),3),height_from='integrated normals')
    out['height_rms_mm'] = {str(b):round(float(v.std()),4) for b,v in parts.items()}
    whole = sum(parts.values())
    tones = priors.split(luma,mm)
    out['height_from_luma'] = {str(b):round(float((v*tones[b]).mean()/max(v.std()*tones[b].std(),1e-12)),3) for b,v in parts.items()}
    out['height_skew'] = round(float((whole**3).mean()/whole.std()**3),3)
    # Direction of the fine grain only; ribs and planks belong to the picture.
    dx,dy = priors.slopes(sum(fine[b] for b in fine if b<=8),mm) if min(fine)<=8 else sharp
    xx,yy,xy = (dx*dx).mean(),(dy*dy).mean(),(dx*dy).mean()
    out['grain'] = round(float(np.hypot(xx-yy,2*xy)/(xx+yy)),3)
    # The same surface as an old texture would show it, 64 texels to the metre.
    size = [max(8,round(s/priors.TEXEL_MM/2)*2) for s in row['size_mm'][::-1]]
    small = lambda x: shrink(x,size)
    at = tuple(s/n for s,n in zip(row['size_mm'][::-1],size))
    seen = np.stack([small(color[...,i]) for i in range(3)],-1).clip(0,1)
    tiny = seen@np.array([.2126,.7152,.0722])
    out['descriptor'] = priors.describe(tiny,at)
    return out


def shrink(x,size):
    """Exact low-pass and resample of a repeating picture."""
    import numpy as np
    f = np.fft.fftshift(np.fft.fft2(x))
    cy,cx = (n//2 for n in x.shape)
    ay,ax = (min(n//2,c) for n,c in zip(size,(cy,cx)))
    cut = f[cy-ay:cy+ay,cx-ax:cx+ax]
    return np.fft.ifft2(np.fft.ifftshift(cut)).real*cut.size/x.size


def judge_matching(doc):
    """How far to lean on look-alike references: the setting that best predicts one left out."""
    import numpy as np
    import priors
    rows = [e for e in doc['entries'] if 'height_rms_mm' in e]
    errors = {}
    for weight in (0,.25,.5,.75,1.):
        found = []
        for e in rows:
            rest = [o for o in rows if o is not e and o['material']==e['material']]
            if len(rest)<3:
                continue
            bands = {b:summary([{**o,'v':o['height_rms_mm'][b]} for o in rest if b in o['height_rms_mm']],'v') for b in e['height_rms_mm']}
            tiny = dict(entries=rest,matching=dict(weight=weight),
                        classes={e['material']:dict(properties=dict(height_rms_mm=dict(value={b:v['value'] for b,v in bands.items() if v})))})
            real,_ = priors.depths(e['material'],e['descriptor'],tiny)
            found += [abs(np.log(max(real[int(b)],1e-4)/max(v,1e-4))) for b,v in e['height_rms_mm'].items() if int(b) in real and 32<=int(b)<=512]
        errors[weight] = round(float(np.exp(np.mean(found))),3)
    best = min(errors,key=errors.get)
    return dict(weight=best,typical_error_factor={str(k):v for k,v in errors.items()},note='depth of a reference predicted from the others in its class')


def summary(rows,key,places=4,unit=.05):
    """Middle value, spread and trust. More samples that agree count for more."""
    import numpy as np
    have = [(r[key],KINDS[r['kind']],f"{r['source']}:{r['id']}") for r in rows if key in r]
    if not have:
        return None
    values = np.array([v for v,_,_ in have],float)
    kinds = [r['kind'] for r in rows if key in r]
    low,high = np.quantile(values,[.25,.75])
    agree = float(np.exp(-(high-low)/max(abs(np.median(values)),unit)/2))
    return dict(value=round(float(np.median(values)),places),low=round(float(low),places),high=round(float(high),places),samples=len(have),
                kind=max(set(kinds),key=kinds.count),confidence=round(float(np.mean([w for _,w,_ in have])*(1-np.exp(-len(have)/3))*agree),2),
                sources=[s for _,_,s in have])


def build(cache,out):
    import numpy as np
    plan_rows = json.loads((cache/'plan.json').read_text())
    pictures = [(r,cache/r['source']/r['id']) for r in plan_rows if r['material']]
    pictures = [(r,p) for r,p in pictures if p.exists() and any(p.iterdir())]
    with ProcessPoolExecutor(4) as pool:
        entries = list(pool.map(measure,pictures))
    spectra = {}
    for r in plan_rows:
        if r['source']=='refractiveindex':
            n,k,f0 = optics(cache/'refractiveindex'/r['id']/'yml.yml')
            spectra[r['id']] = dict(n=n.round(3).tolist(),k=k.round(3).tolist(),f0=f0.round(4).tolist(),kind='measured',
                                    license=r['license'],data=r['files']['yml']['url'])
    classes = {}
    for name in dict.fromkeys(r['material'] for r in plan_rows if r['material']):
        rows = [e for e in entries if e['material']==name]
        props = {k:summary(rows,k,unit=.5 if k=='height_skew' else .05) for k in ('roughness','roughness_std','metal','depth_mm','height_skew','grain')}
        bands = {b:summary([{**r,'v':r['height_rms_mm'][b]} for r in rows if b in r.get('height_rms_mm',{})],'v') for b in map(str,BANDS)}
        bands = {k:v for k,v in bands.items() if v}
        if bands:
            props['height_rms_mm'] = dict(value={k:v['value'] for k,v in bands.items()},low={k:v['low'] for k,v in bands.items()},
                high={k:v['high'] for k,v in bands.items()},kind=max((v['kind'] for v in bands.values()),key=[v['kind'] for v in bands.values()].count),
                samples=max(v['samples'] for v in bands.values()),confidence=round(float(np.mean([v['confidence'] for v in bands.values()])),2),
                sources=max((v['sources'] for v in bands.values()),key=len))
            props['height_from_luma'] = dict(value={b:round(float(np.median([r['height_from_luma'][b] for r in rows if b in r.get('height_from_luma',{})])),2) for b in bands},
                kind='scan',note='correlation of brightness with height; near zero means brightness says nothing about depth')
        if name in COMPOSITION:
            f0 = [float(np.mean(spectra[m]['f0'])) for m in COMPOSITION[name] if m in spectra]
            props['f0'] = dict(value=round(float(np.mean(f0)),4),low=round(min(f0),4),high=round(max(f0),4),samples=len(f0),kind='measured',
                               confidence=.7,sources=['refractiveindex:'+m for m in COMPOSITION[name]],note='pure mineral or binder, smooth and clean')
        if name in METALS:
            props['f0_rgb'] = dict(value=spectra[METALS[name]]['f0'],kind='measured',confidence=.8,sources=['refractiveindex:'+METALS[name]],note='clean metal without oxide')
        classes[name] = dict(properties={k:v for k,v in props.items() if v})
    for name,(rough,f0,samples) in MERL.items():
        props = classes.setdefault(name,dict(properties={}))['properties']
        props['roughness_measured'] = dict(value=rough,kind='measured',samples=samples,confidence=.8,sources=['merl:'+name],note='clean new samples')
        if f0:
            props['f0'] = dict(value=f0,kind='measured',samples=samples,confidence=.75,sources=['merl:'+name])
    check = cross_check(cache,classes)
    used = {e['source'] for e in entries}|{'refractiveindex','merl'}|({'matsynth'} if check else set())
    doc = dict(schema=1,units=dict(height='mm',size='mm',f0='linear reflectance at 612, 549 and 464 nm'),
               kinds=dict(measured='instrument data',scan='worked out by the source from photographs of a real surface',
                          approximated='estimated by the source from one picture',procedural='made by an algorithm'),
               sources={k:v for k,v in SOURCES.items() if k in used},classes=classes,optics=spectra,matsynth_check=check,entries=entries)
    doc['matching'] = judge_matching(doc)
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_text(json.dumps(doc,indent=1,allow_nan=False)+'\n')
    print(f'{len(entries)} materials in {len(classes)} classes, {sum("height_rms_mm" in e for e in entries)} with calibrated depth, {len(spectra)} optical constants')


# Fitted by fit_merl.py: roughness, F0 and usable samples.
MERL = {'painted_metal':(.639,.0251,6),'wood':(.503,.0304,7),'fabric':(.896,None,12)}
MATSYNTH = {'Concrete':'concrete','Stone':'stone','Wood':'wood','Terracotta':'brick','Metal':'metal','Plaster':'plaster','Ceramic':'ceramic','Ground':'dirt'}


def cross_check(cache,classes):
    """Full depth stated by MatSynth against ours. Non-commercial entries are left out."""
    import numpy as np
    folder = cache/'matsynth'/'rows'
    rows = [r['metadata'] for f in sorted(folder.glob('*.json')) for r in json.loads(f.read_text())] if folder.exists() else []
    free = [m for m in rows if m['license'] in ('CC0','CC-BY')]
    result = {}
    for category,name in MATSYNTH.items():
        depths = [m['physical_size']*10*m['height_factor'] for m in free if m['category']==category
                  and m['physical_size']==m['physical_size'] and m['physical_size'] and m['height_factor']]
        ours = classes.get(name,{}).get('properties',{}).get('depth_mm')
        if len(depths)>=3 and ours:
            result[name] = dict(matsynth_depth_mm=round(float(np.median(depths)),1),samples=len(depths),ours_mm=ours['value'],kind='approximated')
    return dict(materials_read=len(rows),left_out_noncommercial=len(rows)-len(free),depth=result) if rows else None


def main():
    parser = argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('step',choices=('plan','fetch','matsynth','build'))
    parser.add_argument('cache',type=Path)
    parser.add_argument('out',type=Path,nargs='?',default=Path(__file__).resolve().parents[1]/'Data'/'references.json')
    args = parser.parse_args()
    result = {'plan':plan,'fetch':fetch,'matsynth':matsynth,'build':lambda c:build(c,args.out)}[args.step](args.cache)
    if result is False:
        raise SystemExit(1)


if __name__=='__main__':
    main()
