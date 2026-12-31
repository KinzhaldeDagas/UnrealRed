"""Regression tests on generated fixtures. Run with unittest discover."""
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Tools'))
import reconstruct as worker
from surfaces import IDS, NAMES


class Reconstruction(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.root = Path(t.name)
        self.src = self.root/'raw'
        self.src.mkdir()
        self.out = self.root/'out'
        y,x = np.indices((32,48))
        self.rgb = np.stack([36+x*3,50+y*5,100+30*np.cos((x+y)*np.pi/4)],-1).astype('uint8')

    def make(self, name='wood.tga', data=None):
        path = self.src/name
        Image.fromarray(self.rgb if data is None else data).save(path)
        return path

    def batch(self,**settings):
        return worker.batch(self.src,self.out,dict(defaults=settings))

    def single(self,**settings):
        result = self.batch(**settings)
        self.assertFalse(result['errors'],result['errors'])
        row = result['sets'][0]
        self.folder = self.out/'sets'/row['id']
        return row

    def image(self,role):
        with Image.open(self.folder/(role+'.png')) as im:
            return np.array(im)

    def test_supported_formats_and_native_color(self):
        for ext in ('dds','bmp','tga','png','jpg','jpeg'):
            self.make('wood.'+ext)
        run = self.batch(profile='legacy')
        self.assertEqual(len(run['sets']),6,run['errors'])
        for row in run['sets']:
            self.folder=self.out/'sets'/row['id']
            with Image.open(self.src/row['source']) as src:
                np.testing.assert_array_equal(self.image('Base'),np.asarray(src.convert('RGBA')))
            self.assertEqual(self.image('Height').dtype,np.uint16)
            self.assertIn('roughness_std',row)

    def test_archives_are_stable_and_read_only(self):
        path = self.make()
        first = self.single()
        second = self.single()
        self.assertEqual(first,second)
        sha = first['source_sha256']
        backup = self.out/'sources'/sha[:2]/sha
        self.assertFalse(backup.stat().st_mode & 0o222)
        self.assertEqual(backup.read_bytes(),path.read_bytes())
        self.make(data=self.rgb[::-1])
        self.assertNotEqual(self.single()['id'],first['id'])
        self.assertEqual(worker.digest(backup.read_bytes()),sha)

    def test_reject_partial_and_stale_runs(self):
        self.make()
        old = self.single()
        pointer = self.out/'current.json'
        prior = pointer.read_bytes()
        (self.src/'other.png').write_bytes(b'invalid')
        self.assertEqual(len(self.batch()['errors']),1)
        self.assertEqual(prior,pointer.read_bytes())
        self.assertEqual(len(self.batch(source_sha256='0'*64)['errors']),2)
        (self.folder/'ORMD.png').write_bytes(b'corrupt')
        self.assertEqual(len(self.batch()['errors']),2)
        self.assertEqual(prior,pointer.read_bytes())
        self.assertFalse(old['eligible'])

    def test_masks_and_mixed(self):
        self.make('stone.png')
        mask=np.full((32,48),IDS['iron'],dtype='uint8')
        mask[:,:24]=IDS['wood']
        guide=self.root/'mask.png'
        Image.fromarray(mask).save(guide)
        row=self.single(mask=str(guide))
        self.assertIn('mixed',row['flags'])
        np.testing.assert_array_equal(mask,self.image('Segments'))
        np.testing.assert_array_equal(self.image('ORMD')[...,2],(mask==IDS['iron'])*255)
        self.assertTrue((self.image('Displacement')[:,23:25]==32768).all())

    def test_alpha_and_scales(self):
        alpha=np.arange(32*48).reshape(32,48).astype('uint8')
        self.make('leaf.png',np.dstack([self.rgb,alpha]))
        for s in (2,4,8):
            row=self.single(scale=s,preview=False)
            np.testing.assert_array_equal(self.image('Base')[...,3],alpha.repeat(s,0).repeat(s,1))
            self.assertEqual(row['relief'],'none')
            self.assertEqual(row['mode'],'masked')
            self.assertFalse(row['eligible'])

    def test_all_labels_and_overrides(self):
        self.make()
        for k in NAMES[1:]:
            row=self.single(preview=False,**{'class':k})
            self.assertEqual(k,row['material'])
            self.assertEqual(row['confidence'],1)
        row=self.single(properties={'wood':{'roughness':.38}})
        self.assertAlmostEqual(self.image('ORMD')[...,1].mean()/255,.38,delta=.04)
        self.assertIn('wood',row['classes'])

    def test_ambiguous_is_conservative(self):
        self.make('a000.png',np.full_like(self.rgb,128))
        row=self.single()
        self.assertIn('uncertain',row['flags'])
        self.assertEqual(row['relief'],'none')
        self.assertEqual(self.image('ORMD')[...,2].max(),0)

    def test_wrap_translation_invariance(self):
        self.make()
        self.single()
        before={k:self.image(k) for k in ('Normal','Bent','ORMD','Height','Base')}
        self.make(data=np.roll(self.rgb,5,axis=1))
        self.single()
        for k,x in before.items():
            np.testing.assert_allclose(self.image(k),np.roll(x,10 if k=='Base' else 5,axis=1),atol=1)

    def test_isoluminant_edges(self):
        rgb=np.zeros_like(self.rgb)
        rgb[:,:24,0]=255
        rgb[:,24:,1]=76
        self.make('brick.png',rgb)
        self.single()
        self.assertGreater(np.ptp(self.image('Height').astype(float)),1000)
        self.assertGreater(np.ptp(self.image('Normal')[...,0]),8)

    def test_onnx_contract_and_guard(self):
        class Model:
            def get_inputs(self): return [type('Input',(),dict(name='x'))]
            def run(self,_,values):
                return [values['x'].repeat(2,2).repeat(2,3)]
        self.make()
        model=self.root/'model'
        model.write_bytes(b'test')
        with patch.object(worker,'session',return_value=Model()):
            row=self.single(model=str(model))
            self.assertLess(row['palette_mae'],.035)
            self.assertTrue(self.batch(model=str(model),scale=4)['errors'])

    def test_illumination_and_limits(self):
        self.make()
        g=self.root/'light.png'
        im=np.full((32,48),128,np.uint8)
        im[:,6:10]=178
        Image.fromarray(im).save(g)
        self.single(scale=1,illumination=str(g))
        out=self.image('Base')
        self.assertLess(out[:,8,:3].mean(),self.rgb[:,8].mean())
        np.testing.assert_array_equal(out[:,1,:3],self.rgb[:,1])
        self.assertTrue(self.batch(scale=8,limit=128)['errors'])
        with self.assertRaises(ValueError):
            worker.batch(self.src,self.src/'bad',{})

    def test_restore_snapshot(self):
        from restore import restore
        path=self.make()
        saved=path.read_bytes()
        original=self.single()
        self.make(data=self.rgb[::-1])
        export=self.root/'restored'
        restore(next((self.out/'runs').glob('*.json')),export)
        self.assertEqual((export/'input'/path.name).read_bytes(),saved)
        cfg=json.loads((export/'config.json').read_bytes())
        second=worker.batch(export/'input',self.root/'other',cfg)
        self.assertEqual(original['hashes'],second['sets'][0]['hashes'])
        with self.assertRaises(FileExistsError):
            restore(self.out/'current.json',export)
