"""Reproducible CPU pilot on a private UnrealRed extraction, independent of inventory."""
from pathlib import Path
import sys
from PIL import Image

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Tools'))
from reconstruct import batch


def main():
    project=Path(__file__).resolve().parents[3]
    src=project/'extractedvpp'
    selected={}
    for path in sorted(src.glob('maps*.vpp/*.tga')):
        try:
            with Image.open(path) as image:
                if min(image.size)>2 and max(image.size)<=256 and image.convert('RGBA').getchannel('A').getbbox():
                    selected[path.relative_to(src).as_posix()]={}
            if len(selected)==1000:
                break
        except OSError as exc:
            print(f'Skipping unreadable input {path}: {exc}')
    if len(selected)!=1000:
        raise RuntimeError('requires 1,000 decodable, nonempty private maps')
    doc=batch(src,project/'Saved/LegacyPBR/Pilot',dict(
        defaults=dict(profile='legacy',preview=False),only_configured=True,textures=selected))
    print(f"{doc['seconds']:.2f} seconds including publication")
    if doc['errors']:
        raise SystemExit(1)


if __name__=='__main__':
    main()
