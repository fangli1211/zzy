import os
import numpy as np
import onnxruntime as ort

model = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                     'models', 'sihe_unet_placeholder.onnx')
sess = ort.InferenceSession(model, providers=['CPUExecutionProvider'])
x = np.zeros((1, 1, 208, 240), dtype=np.float32)
y = sess.run(['softmax.out'], {'input': x})[0]
print('output shape:', y.shape)
print('channel sums min/max:', float(y.sum(axis=1).min()), float(y.sum(axis=1).max()))
print('line-prob min/max:', float(y[0, 1].min()), float(y[0, 1].max()))
assert y.shape == (1, 2, 208, 240)
assert np.isfinite(y).all()
assert np.allclose(y.sum(axis=1), 1.0, atol=1e-5)
print('ONNX_INFERENCE_OK = true')
