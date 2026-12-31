"""Optional runtime integration fixture. No pretrained weights or network."""
import sys
from pathlib import Path
import tempfile
import unittest
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Tools'))
import reconstruct
try:
    from onnx import helper as oh, TensorProto, save
    import onnxruntime
except ImportError:
    oh=None


@unittest.skipIf(oh is None,'install onnx and onnxruntime for inference integration')
class Inference(unittest.TestCase):
    def test_scale_contract(self):
        # Dynamic dimensions and tiled halo. A deterministic convolution with
        # pixel shuffle exercises the backend without asserting learned quality.
        with tempfile.TemporaryDirectory() as folder:
            rgb=np.random.default_rng(0).uniform(0,1,(132,143,3)).astype('f')
            for scale in (2,4,8):
                path=str(Path(folder)/f'sr{scale}.onnx')
                x=oh.make_tensor_value_info('x',TensorProto.FLOAT,[1,3,None,None])
                y=oh.make_tensor_value_info('y',TensorProto.FLOAT,[1,3,None,None])
                weights=np.tile(np.eye(3,dtype='f'),(scale*scale,1)).reshape(-1,3,1,1)
                kernel=oh.make_tensor('kernel',TensorProto.FLOAT,weights.shape,weights.flatten())
                graph=oh.make_graph([oh.make_node('Conv',['x','kernel'],['z'],kernel_shape=[1,1]),
                                     oh.make_node('DepthToSpace',['z'],['y'],blocksize=scale)],
                                    'test',[x],[y],[kernel])
                model=oh.make_model(graph,opset_imports=[oh.make_opsetid('',13)],ir_version=9)
                save(model,path)
                cfg=reconstruct.validate_cfg(dict(scale=scale,model=path))
                out=reconstruct.upscale(rgb,cfg)
                self.assertEqual(out.shape,(132*scale,143*scale,3))
                self.assertTrue(np.isfinite(out).all())
                self.assertGreaterEqual(out.min(),0)
                self.assertLessEqual(out.max(),1)
