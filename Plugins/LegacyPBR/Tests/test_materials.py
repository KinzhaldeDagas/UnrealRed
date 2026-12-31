"""What names and colours may and may not claim about a material, and the MERL fit."""
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Tools'))
import fit_merl
import reconstruct as worker
from surfaces import IDS, METALS, name_evidence, rust


class Inventory(unittest.TestCase):
    def test_bare_rock_is_matte_as_in_the_game(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            keys = ('logical_name','archive','source_path','source_sha256','has_alpha','frame_count','usage',
                    'surface_role','material_type','confidence','tileable','roughness_min','roughness_max','eligible','skip_reason')
            rows = [(n+'.tga','maps1.vpp',f'extractedvpp/maps1.vpp/{n}.tga','0'*64,'False','1','world',
                     'seamless_surface',kind,'high','True','0.49','0.58','True','') for n,kind in (('rck_a','rock'),('cem_a','concrete'))]
            table = root/'inventory.tsv'
            table.write_text('\n'.join('\t'.join(r) for r in [keys,*rows]))
            found = worker.inventory_config(root,table,'legacy',True)[0]['textures']
        self.assertEqual(found['maps1.vpp/rck_a.tga']['properties'],{'stone':{'roughness':.97,'specular':0.}})
        self.assertEqual(found['maps1.vpp/cem_a.tga']['properties'],{'concrete':{'roughness':.714}})


class Names(unittest.TestCase):
    def test_family(self):
        for name,convention,want in (
            ('mtl_wall01','redfaction','painted_metal'), ('rck_red04','redfaction','stone'),
            ('sld_floor','redfaction','constructed_solid'), ('sld_floor','generic',None),
            ('rusty_metal','generic','rusted_metal'), ('castlebrick01','generic','brick'),
            ('mtl_wood_crate','redfaction','wood'), ('mtl_chrome02','redfaction','metal'),
            ('painted_steel','generic','painted_metal'), ('zz_0412','generic',None)):
            with self.subTest(name): self.assertEqual(name_evidence(name,convention)[0],want)

    def test_metal_in_a_name_is_not_bare_metal(self):
        for name in ('metal_wall','mtl_panel_blue','metalfloor'):
            self.assertNotIn(name_evidence(name,'redfaction')[0],METALS)

    def test_two_materials_are_not_guessed(self):
        self.assertIsNone(name_evidence('wood_brick')[0])

    def test_objects(self):
        for name in ('mtl_exitsign','wall_light02','keypad'): self.assertTrue(name_evidence(name)[3])
        self.assertFalse(name_evidence('rck_wall')[3])


class Pictures(unittest.TestCase):
    def test_rust_hue(self):
        self.assertGreater(rust(np.float32([[[.45,.24,.12]]])).item(),.9)
        for colour in ([.8,.75,.1],[.8,.05,.05],[.4,.4,.4],[.1,.2,.6]):
            with self.subTest(colour): self.assertLess(rust(np.float32([[colour]])).item(),.1)

    def make(self,name,data,**settings):
        with tempfile.TemporaryDirectory() as t:
            src,out = Path(t)/'raw',Path(t)/'out'
            src.mkdir()
            Image.fromarray(data).save(src/name)
            run = worker.batch(src,out,dict(defaults=dict(profile='legacy',convention='redfaction',**settings)))
            self.assertFalse(run['errors'],run['errors'])
            row = run['sets'][0]
            self.normal = np.array(Image.open(out/'sets'/row['id']/'Normal.png'))
            return row,{k:np.array(Image.open(out/'sets'/row['id']/(k+'.png'))) for k in ('Base','ORMD','Segments')}

    def test_rust_patch_on_painted_metal(self):
        rgb = np.full((64,64,3),(90,100,110),'uint8')
        rgb[16:48,16:48] = (115,61,31)
        _,maps = self.make('mtl_panel.png',rgb)
        self.assertEqual(maps['Segments'][32,32],IDS['rusted_metal'])
        self.assertEqual(maps['Segments'][2,2],IDS['painted_metal'])
        self.assertEqual(maps['ORMD'][...,2].max(),0)  # neither paint nor rust conducts
        self.assertGreater(maps['ORMD'][32,32,1],maps['ORMD'][2,2,1])
        np.testing.assert_array_equal(maps['Base'][...,:3],rgb)

    def test_native_relief_is_visible_and_faces_the_right_way(self):
        rgb = np.full((64,64,3),130,'uint8')
        rgb[:,30:34] = 60  # a painted joint
        row,_ = self.make('cem_wall.png',rgb)
        self.assertEqual(row['material'],'concrete')
        x = self.normal[32,:,0].astype(float)-127.5
        self.assertGreater(x[26:31].max(),12)   # the left bank leans right, into the joint
        self.assertLess(x[33:38].min(),-12)
        self.assertLess(np.abs(x[8:16]).max(),4)

    def test_native_steel_is_not_a_full_mirror(self):
        _,maps = self.make('mtl_chrome02.png',np.full((32,32,3),150,'uint8'))
        np.testing.assert_allclose(maps['ORMD'][...,2],.3*255,atol=1)

    def test_object_is_held_for_review(self):
        row,_ = self.make('mtl_exitsign.png',np.full((32,32,3),90,'uint8'))
        self.assertIn('object',row['flags'])


class Vbm(unittest.TestCase):
    def raw(self,fmt,frames,*pixels):
        return b'.vbm'+np.array([2,len(pixels),1,fmt,1,frames,0],'<u4').tobytes()+np.array(pixels,'<u2').tobytes()

    def test_pixels_match_the_game(self):
        for fmt,pixel,want in ((0,0x7C00,(255,0,0,255)),(0,0x801F,(0,0,255,0)),(1,0x8F0A,(255,0,170,136)),(2,0x07E0,(0,255,0,255))):
            with self.subTest((fmt,pixel)): self.assertEqual(worker.decode(self.raw(fmt,1,pixel)).getpixel((0,0)),want)

    def test_rejects_animation_and_truncation(self):
        for raw in (self.raw(2,3,1,1,1),self.raw(2,1,1,2,3)[:-1],self.raw(7,1,1),b'.vbm'):
            with self.assertRaises(ValueError): worker.decode(raw)


class Merl(unittest.TestCase):
    def test_recovers_known_material(self):
        t = np.radians(((np.arange(90)+.5)/90)**2*90)[:,None]
        d = np.radians(np.arange(90)+.5)[None]
        th,td = (v.ravel() for v in np.broadcast_arrays(t,d))
        for metal,p in ((False,np.array([.3,.05,.2,.3,.4])),(True,np.array([.25,.9,.7,.4]))):
            brdf = fit_merl.model(p,th,td,metal).reshape(3,90,90,1)/fit_merl.SCALE[...,None]
            raw = np.array([90,90,180],'<i4').tobytes()+np.broadcast_to(brdf,(3,90,90,180)).astype('<f8').tobytes()
            got = fit_merl.fit(('x',raw,metal))
            self.assertAlmostEqual(got['roughness'],p[0],2)
            np.testing.assert_allclose(got['f0'],p[1:4] if metal else p[1:2],atol=.01)

    def test_rejects_other_files(self):
        with self.assertRaises(ValueError): fit_merl.load(b'\0'*100)


if __name__=='__main__':
    unittest.main()
