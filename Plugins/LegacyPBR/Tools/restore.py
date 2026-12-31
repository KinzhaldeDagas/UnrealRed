"""Export an archived run to a new directory without touching live sources."""
import argparse
import json
from pathlib import Path
import re
import tempfile

from reconstruct import canonical,digest


def restore(report,destination):
    path=report.resolve()
    destination=destination.resolve()
    if destination.exists():
        raise FileExistsError(destination)
    data=path.read_bytes()
    root=path.parent
    if root.name=='runs':
        if path.stem!=digest(data):
            raise ValueError('run manifest changed')
        root=root.parent
    doc=json.loads(data)
    if doc['schema']!=1 or doc['errors'] or not doc['sets']:
        raise ValueError('choose a complete run')

    def blob(key):
        if not re.fullmatch('[0-9a-f]{64}',key):
            raise ValueError('bad archive key')
        content=(root/'sources'/key[:2]/key).read_bytes()
        if digest(content)!=key:
            raise ValueError('corrupt source or guide')
        return content

    destination.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        stage=Path(temp)/'stage'
        sources=stage/'input'
        sources.mkdir(parents=True)
        (stage/'guides').mkdir()
        recipes={}
        for item in doc['sets']:
            rel=item['source']
            target=(sources/rel).resolve()
            if sources not in target.parents or Path(rel).is_absolute() or target.exists():
                raise ValueError('duplicate or unsafe path')
            target.parent.mkdir(parents=True,exist_ok=True)
            target.write_bytes(blob(item['source_sha256']))
            cfg=item['recipe'].copy()
            for role in ('mask','illumination','emission'):
                if cfg[role]:
                    key=cfg[role]
                    (stage/'guides'/key).write_bytes(blob(key))
                    cfg[role]=str(destination/'guides'/key)
            if cfg.get('model') and digest(Path(cfg['model']).read_bytes())!=cfg.pop('model_hash'):
                raise ValueError('restore requires the original local model')
            recipes[rel]=cfg
        (stage/'config.json').write_bytes(canonical(dict(textures=recipes,only_configured=True)))
        stage.rename(destination)


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('report',type=Path)
    parser.add_argument('destination',type=Path)
    args=parser.parse_args()
    restore(args.report,args.destination)
