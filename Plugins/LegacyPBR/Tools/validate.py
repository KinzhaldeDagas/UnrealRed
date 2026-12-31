"""Build a private regression corpus from the project's own extracted maps."""
import argparse
from pathlib import Path
import json
import shutil
import numpy as np
from PIL import Image,ImageDraw
from reconstruct import batch,digest,encode
from surfaces import IDS

CASES = {
    'maps3.vpp/rck_brownstone01.tga': 'stone',
    'maps3.vpp/sld_wood_floor01.tga': 'wood',
    'maps4.vpp/mtl_heavy_iron01.tga': 'iron',
    'maps1.vpp/sld_admin_carpet03.tga': 'fabric',
    'maps4.vpp/Veg_Leaf01.tga': 'vegetation',
    'maps1.vpp/enviro_guard_glass.tga': 'glass',
    'maps1.vpp/mtl_glasswire01_A.tga': None,
}


def corpus(project,root):
    folder=root/'Fixtures'
    folder.mkdir(parents=True,exist_ok=True)
    options={}
    for rel,category in CASES.items():
        source=project/'extractedvpp'/rel
        target=folder/source.name
        if not target.exists() or digest(target.read_bytes())!=digest(source.read_bytes()):
            if target.exists():
                raise RuntimeError(f'fixture changed {target}, choose a fresh validation folder')
            shutil.copyfile(source,target)
        if category=='iron':
            options[source.name]=dict(profile='maximum',scale=4)
        if category=='wood':
            options[source.name]=dict(profile='legacy')
    # Known two-material reference and an indexed guide for repeatable IoU.
    im=Image.new('RGB',(256,128))
    for x,name in [(0,'sld_wood_floor01.tga'),(128,'mtl_heavy_iron01.tga')]:
        with Image.open(folder/name) as src:
            im.paste(src.convert('RGB').resize((128,128)),(x,0))
    im.save(folder/'wood_iron.png')
    guide=Image.new('L',im.size,IDS['wood'])
    ImageDraw.Draw(guide).rectangle((128,0,255,127),fill=IDS['iron'])
    guide.save(root/'mixed-mask.png')
    options['wood_iron.png']=dict(mask=str(root/'mixed-mask.png'),tile=False)
    return folder,dict(textures=options)


def compressed_bytes(w,h,block):
    n=0
    while True:
        n+=max(1,(w+3)//4)*max(1,(h+3)//4)*block
        if w==h==1:
            return n
        w,h=max(w//2,1),max(h//2,1)


def evaluate(project,root):
    src,config=corpus(project,root)
    (root/'validation.json').write_text(json.dumps(config,indent=2))
    report=batch(src,root/'Library',config)
    if report['errors']:
        raise ValueError(report['errors'])
    expected={Path(k).name:v for k,v in CASES.items()}
    sheet=Image.new('RGB',(1536,1264),(18,23,30))
    draw=ImageDraw.Draw(sheet)
    draw.text((20,12),'Legacy PBR   /   Lighting comparison',fill='white',font_size=28)
    draw.text((20,52),'CPU estimates under neutral, warm grazing and cool side lighting. Transparency is composited over a grid. Confidence is heuristic.',fill=(171,193,217),font_size=17)
    results=[]
    for i,row in enumerate(report['sets']):
        name=row['source']
        assert expected.get(name) in (None,row['material']),name
        folder=root/'Library'/'sets'/row['id']
        w,h,s=row['width'],row['height'],row['scale']
        def load(role):
            with Image.open(folder/(role+'.png')) as f:
                return np.array(f)
        original=load('Source')
        base=load('Base')
        assert np.array_equal(base[...,3],np.repeat(np.repeat(original[...,3],s,0),s,1))
        if name=='wood_iron.png':
            assert 'mixed' in row['flags']
            assert (load('ORMD')[:,:128,2]==0).all() and (load('ORMD')[:,128:,2]==255).all()
        normal=load('Normal')/127.5-1
        assert np.abs(np.linalg.norm(normal,axis=-1)-1).max()<.01
        back=np.asarray(Image.fromarray(base[...,:3]).resize((w,h),Image.Resampling.BOX))
        err=np.abs(back.astype(float)-original[...,:3]).mean()/255
        assert err<.03 and row['seam_after']<=row['seam_before']+.03
        extra=4 if row['profile']=='legacy' or row['mode']=='glass' else 5
        size=compressed_bytes(w*s,h*s,8 if row['mode']=='opaque' else 16)+extra*compressed_bytes(w,h,16)
        x=(i%4)*384
        y=90+(i//4)*583
        draw.text((x+16,y),name,fill=(236,243,255),font_size=17)
        color=(255,188,102) if row['flags'] else (118,211,179)
        caption=f"{row['material']}   {row['confidence']:.0%}    /    {row['profile']}"
        if row['flags']:
            caption+='    /    review'
        draw.text((x+16,y+24),caption,fill=color,font_size=14)
        views=[load(role) for role in ('Original','Reconstructed')]
        grid=np.indices((164,164))//12
        board=((grid[0]+grid[1])%2*38+67).astype('uint8')
        for j,v in enumerate(views):
            left=x+16+j*177
            draw.text((left,y+48),('Source','Reconstructed')[j],fill=(158,182,207),font_size=15)
            for index,swatch in enumerate(np.split(v,3)):
                top=y+73+index*166
                height=int(164*min(1,h/w))
                width=int(164*min(1,w/h))
                alpha=Image.fromarray(original[...,3]).resize((width,height))
                tile=Image.fromarray(swatch).resize((width,height))
                canvas=Image.fromarray(board).convert('RGB')
                # Repeat wide swatches once to show the wrap at native aspect.
                for dy in range(0,164,height):
                    for dx in range(0,164,width):
                        canvas.paste(tile,(dx,dy),alpha)
                sheet.paste(canvas,(left,top))
        results.append(dict(source=name,material=row['material'],confidence=row['confidence'],
                            flags=row['flags'],profile=row['profile'],mode=row['mode'],
                            source_roundtrip_mae=err,wrap_delta=row['seam_after']-row['seam_before'],
                            roughness_sd=row['roughness_std'],estimated_bcn_full_mips=size,
                            lighting_mae=[float(v.mean())/255 for v in np.split(np.abs(views[0].astype(float)-views[1]),3)]))
    sheet.save(root/'comparison.png')
    (root/'metrics.json').write_text(json.dumps(results,indent=2))
    print('Max color MAE',max(r['source_roundtrip_mae'] for r in results),
          'BCn bytes excluding shared plates',sum(r['estimated_bcn_full_mips'] for r in results))


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--project',type=Path,default=Path(__file__).resolve().parents[3])
    args=parser.parse_args()
    evaluate(args.project,args.project/'Saved/LegacyPBR')
