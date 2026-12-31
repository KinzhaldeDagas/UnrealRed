"""Read native LegacyBake captures and fail if a render pass is missing or blank."""
import argparse
from pathlib import Path
import json
import re

from PIL import Image,ImageDraw
import numpy as np


def check(report,captures,log):
    entries=json.loads(report.read_bytes())['sets']
    timings={}
    memory={}
    for line in log.read_text(errors='replace').splitlines():
        m=re.search(r'LegacyCapture .*[/\\]([a-f0-9]{24}_(?:PBR|Source)_\d)\.png synchronized capture \+ readback ([0-9.]+) ms',line)
        if m:
            timings[m[1]]=float(m[2])
        m=re.search(r' ([a-f0-9]{24}) full mip bytes excluding shared textures (\d+)',line)
        if m:
            memory[m[1]]=int(m[2])
    summary=[]
    sheet=Image.new('RGB',(1200,84+len(entries)*176),(16,20,25))
    draw=ImageDraw.Draw(sheet)
    draw.text((16,10),'Unreal Engine 5.7    /    Material comparison',font_size=23,fill='white')
    for i,title in enumerate(['Neutral','Warm grazing','Cool side']):
        draw.text((208+i*330,50),title+'     Source   /   PBR',font_size=15,fill=(158,182,207))
    for i,entry in enumerate(entries):
        key=entry['id'][:24]
        y=84+i*176
        draw.text((16,y+50),entry['source'],font_size=13,fill='white')
        draw.text((16,y+72),entry['profile'],font_size=14,fill=(121,204,163))
        data=dict(source=entry['source'],key=key,full_mips=memory.get(key),views=[])
        for l in range(3):
            pair=[]
            for side,name in enumerate(('Source','PBR')):
                stem=f'{key}_{name}_{l}'
                with Image.open(captures/(stem+'.png')) as image:
                    image=image.convert('RGB')
                    view=np.array(image,dtype='f')
                    sheet.paste(image.resize((160,160)),(208+l*330+side*162,y))
                pair.append(view)
                data['views'].append(dict(view=stem,peak=int(view.max()),
                    mean=float(view.mean()),stddev=float(view.std()),sync_ms=timings.get(stem)))
            data.setdefault('mean_absolute_delta',[]).append(float(np.abs(pair[0]-pair[1]).mean()))
        summary.append(data)
    (captures/'capture-metrics.json').write_text(json.dumps(summary,indent=2))
    sheet.save(captures/'comparison.png')
    blank=[v['view'] for s in summary for v in s['views'] if v['stddev']<.5]
    times=[v['sync_ms'] for s in summary for v in s['views'] if v['sync_ms'] is not None]
    print(len(summary),'sets.',len(blank),'blank or constant views.')
    if times:
        print('Synchronized capture + readback median / P95 ms',np.percentile(times,[50,95]))
    if blank:
        raise ValueError(blank)
    identical=[s['source'] for s in summary if max(s['mean_absolute_delta'])<.01]
    if identical:
        raise ValueError('No visible shading difference, check shader fallback: '+str(identical))


if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('report',type=Path)
    p.add_argument('captures',type=Path)
    p.add_argument('log',type=Path)
    args=p.parse_args()
    check(args.report,args.captures,args.log)
