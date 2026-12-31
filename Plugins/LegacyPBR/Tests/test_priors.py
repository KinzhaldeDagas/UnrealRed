"""Real sizes and depths: the reference database and what is made from it."""
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Tools'))
import priors
import reconstruct as worker
import references

DB = json.loads(priors.DATABASE.read_text())
SQUARE = (15.625,15.625)


def wall(seed=3,size=256):
    """Repeating picture with detail at every scale."""
    f = np.fft.fft2(np.random.default_rng(seed).standard_normal((size,size)))
    length = priors.frequencies((size,size),SQUARE)[2]
    z = np.fft.ifft2(f/np.maximum(length,1/4000)).real
    grey = np.clip(.45+.09*z/z.std(),.05,.95)
    return np.repeat(grey[...,None],3,-1)


class Database(unittest.TestCase):
    def test_every_value_says_where_it_comes_from(self):
        for name,c in DB['classes'].items():
            for key,p in c['properties'].items():
                with self.subTest(f'{name} {key}'):
                    self.assertIn(p['kind'],DB['kinds'])
                    if key!='height_from_luma':
                        self.assertTrue(0<p['confidence']<=1)
                        self.assertTrue(p['sources'])
                        self.assertTrue({s.split(':')[0] for s in p['sources']}<=set(DB['sources']))

    def test_licences_allow_derived_numbers(self):
        for e in DB['entries']:
            self.assertRegex(e['license'],'CC0')
            self.assertTrue(e['page'].startswith('https://'))
        self.assertGreater(DB['matsynth_check']['left_out_noncommercial'],0)

    def test_no_picture_is_shipped(self):
        self.assertEqual([p.suffix for p in priors.DATABASE.parent.iterdir() if p.is_file() and not p.name.startswith('.')],['.json'])
        self.assertLess(priors.DATABASE.stat().st_size,1e6)

    def test_known_optics(self):
        for name,f0,within in (('water',.0204,.001),('quartz',.035,.002),('gold',(.95,.78,.36),.06),('iron',(.53,.51,.49),.03)):
            with self.subTest(name): np.testing.assert_allclose(DB['optics'][name]['f0'],np.broadcast_to(f0,3),atol=within)

    def test_optical_file_reader(self):
        with tempfile.TemporaryDirectory() as t:
            p = Path(t)/'x.yml'
            p.write_text('REFERENCES: "a: b"\nDATA:\n  - type: formula 5\n    wavelength_range: 0.4 0.8\n    coefficients: 1.5 0 1\n'
                         '  - type: tabulated k\n    data: |\n        0.4 0.1\n        0.8 0.1\nSPECS:\n  a: 1\n')
            n,k,f0 = references.optics(p)
            np.testing.assert_allclose(n,1.5); np.testing.assert_allclose(k,.1)
            np.testing.assert_allclose(f0,(.25+.01)/(6.25+.01))


class Heights(unittest.TestCase):
    def test_octaves_rebuild_the_picture(self):
        y = wall()[...,0]
        parts = priors.split(y,SQUARE)
        inside = sum(parts.values())
        self.assertGreater(np.corrcoef(inside.ravel(),y.ravel())[0,1],.95)

    def test_normals_to_height_and_back(self):
        y = wall()[...,0]*40
        f = np.fft.fft2(y); f[y.shape[0]//2] = 0; f[:,y.shape[1]//2] = 0; f[0,0] = 0
        y = np.fft.ifft2(f).real  # a central difference cannot see the finest wave
        np.testing.assert_allclose(priors.integrate(*priors.slopes(y,(3.,5.)),(3.,5.)),y,atol=1e-8)

    def test_depth_is_in_the_real_range(self):
        for name in ('concrete','stone','wood','painted_metal'):
            height,_ = priors.relief(wall(),SQUARE,name)
            real = np.sqrt(sum(v*v for k,v in priors.prior(name,'height_rms_mm')['value'].items() if 32<=int(k)<=1024))
            with self.subTest(name): self.assertTrue(.1*real<height.std()<3*real,(height.std(),real))

    def test_order_of_classes(self):
        depth = {m:priors.relief(wall(),SQUARE,m)[0].std() for m in ('wood','concrete','stone')}
        self.assertLess(depth['wood'],depth['concrete']); self.assertLess(depth['concrete'],depth['stone'])

    def test_flat_paint_stays_flat(self):
        self.assertEqual(priors.relief(np.full((64,64,3),.4),SQUARE,'stone')[0].std(),0)

    def test_joints_sink_whether_dark_or_light(self):
        for line in (.2,.8):
            rgb = np.full((256,256,3),.5)
            rgb[::32] = line; rgb[1::32] = line
            height,_ = priors.relief(rgb,SQUARE,'brick')
            with self.subTest(line): self.assertLess(height[32].mean(),height[48].mean())

    def test_unknown_class_has_no_invented_depth(self):
        self.assertEqual(priors.relief(wall(),SQUARE,'glass')[0].std(),0)

    def test_grain_plates(self):
        for name in worker.NAMES:
            p = priors.packed_plate(name)
            seam = abs(p[0].astype(int)-p[-1]).mean(),abs(p[511].astype(int)-p[512]).mean()
            with self.subTest(name):
                self.assertEqual(p.shape,(1024,1024,4))
                self.assertLess(seam[0],seam[1]*1.6+2)
                np.testing.assert_allclose(p[...,:2].mean((0,1)),127.5,atol=4)


class Batches(unittest.TestCase):
    def run_one(self,root,data,name='rck_wall.png',**settings):
        src,out = root/'raw',root/'out'
        src.mkdir(exist_ok=True)
        Image.fromarray(data).save(src/name)
        run = worker.batch(src,out,dict(defaults={**dict(convention='redfaction',tile_mm=4000,preview=False),**settings}))
        self.assertFalse(run['errors'],run['errors'])
        row = run['sets'][0]
        return run,row,{p.stem:np.array(Image.open(p)) for p in (out/'sets'/row['id']).glob('*.png')}

    def test_channels_agree(self):
        """Normals, displacement and occlusion describe one surface."""
        with tempfile.TemporaryDirectory() as t:
            _,row,m = self.run_one(Path(t),(wall()*255).astype('uint8'),profile='enhanced')
        self.assertEqual(row['physical']['exaggeration'],1)
        depth = m['Displacement']/65535*row['physical']['relief_mm']
        gx,gy = priors.slopes(depth,SQUARE)
        n = m['Normal'].astype(float)/127.5-1
        for g,axis in ((gx,0),(gy,1)):
            self.assertGreater(np.corrcoef(g.ravel(),(-n[...,axis]/n[...,2]).ravel())[0,1],.95)
        dark = m['ORMD'][...,0]<np.quantile(m['ORMD'][...,0],.1)
        self.assertLess(depth[dark].mean(),depth.mean())

    def test_seam_and_shift(self):
        """Moving the picture moves the result: no edge is special."""
        a = (wall()*255).astype('uint8')
        with tempfile.TemporaryDirectory() as t, tempfile.TemporaryDirectory() as u:
            _,_,m = self.run_one(Path(t),a,profile='enhanced',scale=1)
            _,_,n = self.run_one(Path(u),np.roll(a,(61,97),(0,1)),profile='enhanced',scale=1)
        for k in ('Normal','ORMD','Base'):
            with self.subTest(k): self.assertLessEqual(abs(np.roll(m[k].astype(int),(61,97),(0,1))-n[k]).max(),1)

    def test_native_profile_keeps_picture_and_strength(self):
        a = (wall()*255).astype('uint8')
        with tempfile.TemporaryDirectory() as t:
            _,row,m = self.run_one(Path(t),a,profile='legacy')
        np.testing.assert_array_equal(m['Base'][...,:3],a)
        self.assertGreater(row['physical']['exaggeration'],1)

    def test_database_change_makes_new_sets_and_keeps_old(self):
        with tempfile.TemporaryDirectory() as t:
            root,other = Path(t),Path(t)/'other.json'
            _,first,_ = self.run_one(root,(wall()*255).astype('uint8'))
            other.write_text(priors.DATABASE.read_text()+' ')
            keep = priors.DATABASE
            try:
                priors.DATABASE = other
                _,second,_ = self.run_one(root,(wall()*255).astype('uint8'))
            finally:
                priors.DATABASE = keep
            self.assertNotEqual(first['id'],second['id'])
            self.assertTrue((root/'out'/'sets'/first['id']/'meta.json').exists())

    def test_every_class_in_a_run_has_grain(self):
        with tempfile.TemporaryDirectory() as t:
            run,row,_ = self.run_one(Path(t),(wall(size=64)*255).astype('uint8'))
            sha = run['plates'][row['material']]
            self.assertTrue((Path(t)/'out'/'sources'/sha[:2]/sha).exists())

    def test_dark_picture_is_not_clean_metal(self):
        metal = {}
        for level in (40,200):
            with tempfile.TemporaryDirectory() as t:
                _,_,m = self.run_one(Path(t),np.full((64,64,3),level,'uint8'),profile='enhanced',convention='generic',**{'class':'iron'})
            metal[level] = m['ORMD'][...,2].mean()/255
        self.assertLess(metal[40],.35); self.assertGreater(metal[200],.95)

    def test_red_faction_metal_is_capped(self):
        with tempfile.TemporaryDirectory() as t:
            _,_,m = self.run_one(Path(t),np.full((64,64,3),200,'uint8'),profile='enhanced',**{'class':'metal'})
        self.assertAlmostEqual(m['ORMD'][...,2].max()/255,.3,2)

    def test_bad_sizes_are_refused(self):
        for bad in (dict(tile_mm=1),dict(tile_mm=float('nan')),dict(exaggeration=-1)):
            with self.subTest(bad), self.assertRaises(ValueError): worker.validate_cfg(bad)


if __name__=='__main__':
    unittest.main()
