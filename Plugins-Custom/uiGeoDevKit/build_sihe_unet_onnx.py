"""Build the Sihe U-Net ARCHITECTURE PLACEHOLDER as ONNX.

Input : NCHW float32 [1,1,208,240]
Output: softmax probabilities NCHW [1,2,208,240]  (channel 1 = 'line')

No trained Sihe weights are available in the unpacked workbench, so all
learnable tensors are deterministic random placeholders (seed 42). This model
is only for validating the ONNX -> C++ inference pipeline.
"""
import os
import numpy as np
import onnx
from onnx import helper, TensorProto, checker

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                   'models', 'sihe_unet_placeholder.onnx')
rng = np.random.default_rng(42)

nodes = []
initializers = []


def add_init(name, arr):
    initializers.append(helper.make_tensor(name, TensorProto.FLOAT,
                                           arr.shape, arr.astype(np.float32).ravel()))
    return name


def conv(name, x, in_ch, out_ch, kernel=3, pads=1):
    w = add_init(name + '.W', (rng.normal(0, 0.05, (out_ch, in_ch, kernel, kernel))))
    b = add_init(name + '.B', np.zeros(out_ch, dtype=np.float32))
    y = name + '.out'
    nodes.append(helper.make_node('Conv', [x, w, b], [y], name=name,
                                  kernel_shape=[kernel, kernel],
                                  pads=[pads, pads, pads, pads], strides=[1, 1]))
    return y, out_ch


def bn(name, x, ch):
    scale = add_init(name + '.scale', np.ones(ch, dtype=np.float32))
    bias = add_init(name + '.bias', np.zeros(ch, dtype=np.float32))
    mean = add_init(name + '.mean', np.zeros(ch, dtype=np.float32))
    var = add_init(name + '.var', np.ones(ch, dtype=np.float32))
    y = name + '.out'
    nodes.append(helper.make_node('BatchNormalization', [x, scale, bias, mean, var],
                                  [y], name=name, epsilon=1e-5, momentum=0.9))
    return y


def relu(name, x):
    y = name + '.out'
    nodes.append(helper.make_node('Relu', [x], [y], name=name))
    return y


def block(prefix, x, in_ch, out_ch):
    y, _ = conv(prefix + '.conv1', x, in_ch, out_ch)
    y = bn(prefix + '.bn1', y, out_ch)
    y = relu(prefix + '.relu1', y)
    y, _ = conv(prefix + '.conv2', y, out_ch, out_ch)
    y = bn(prefix + '.bn2', y, out_ch)
    y = relu(prefix + '.relu2', y)
    return y, out_ch


def pool(name, x):
    y = name + '.out'
    nodes.append(helper.make_node('MaxPool', [x], [y], name=name,
                                  kernel_shape=[2, 2], strides=[2, 2],
                                  pads=[0, 0, 0, 0]))
    return y


def up(name, x, skip, in_ch, out_ch):
    w = add_init(name + '.W', (rng.normal(0, 0.05, (in_ch, out_ch, 2, 2))))
    b = add_init(name + '.B', np.zeros(out_ch, dtype=np.float32))
    y = name + '.out'
    nodes.append(helper.make_node('ConvTranspose', [x, w, b], [y], name=name,
                                  kernel_shape=[2, 2], strides=[2, 2],
                                  pads=[0, 0, 0, 0], output_padding=[0, 0]))
    cat = name + '.cat'
    nodes.append(helper.make_node('Concat', [y, skip], [cat], name=name + '.concat', axis=1))
    # concat adds the skip's channel count; caller supplies it explicitly below
    return cat, out_ch


# Encoder
x, ch = 'input', 1
e1, c1 = block('enc1', x, ch, 16)
p1 = pool('pool1', e1)
e2, c2 = block('enc2', p1, c1, 32)
p2 = pool('pool2', e2)
e3, c3 = block('enc3', p2, c2, 64)
p3 = pool('pool3', e3)
e4, c4 = block('enc4', p3, c3, 128)
p4 = pool('pool4', e4)
bneck, cb = block('bneck', p4, c4, 256)

# Decoder
d4, _ = up('up4', bneck, e4, 256, 128)
d4, cd4 = block('dec4', d4, 128 + c4, 128)
d3, _ = up('up3', d4, e3, 128, 64)
d3, cd3 = block('dec3', d3, 64 + c3, 64)
d2, _ = up('up2', d3, e2, 64, 32)
d2, cd2 = block('dec2', d2, 32 + c2, 32)
d1, _ = up('up1', d2, e1, 32, 16)
d1, cd1 = block('dec1', d1, 16 + c1, 16)

out, _ = conv('output_conv', d1, cd1, 2, kernel=1, pads=0)
prob = 'softmax.out'
nodes.append(helper.make_node('Softmax', [out], [prob], name='softmax', axis=1))

graph = helper.make_graph(nodes, 'sihe_unet_placeholder',
                          [helper.make_tensor_value_info('input', TensorProto.FLOAT,
                                                         [1, 1, 208, 240])],
                          [helper.make_tensor_value_info(prob, TensorProto.FLOAT,
                                                         [1, 2, 208, 240])],
                          initializer=initializers)
model = helper.make_model(graph, opset_imports=[helper.make_opsetid('', 13)])
model.ir_version = 8
checker.check_model(model)
os.makedirs(os.path.dirname(OUT), exist_ok=True)
onnx.save(model, OUT)
print('ONNX saved:', OUT)
print('nodes:', len(nodes), 'initializers:', len(initializers))
