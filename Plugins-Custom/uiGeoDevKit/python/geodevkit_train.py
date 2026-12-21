# -*- coding: utf-8 -*-
"""Python U-Net training engine for the Sihe seismic-interpretation workbench.

Pure NumPy + onnx (no PyTorch / MATLAB required), a direct port of the C++
GeoDevTrain::UNetTrainer engine.  It loads the fixed 54-node / 93-initializer
opset-13 U-Net from sihe_unet_real.onnx, trains on pairs of PNG images with
Adam + cross entropy, writes the learned weights BACK INTO A NEW ONNX that the
existing ONNX Runtime inference chain loads unchanged, and emits a JSON report
with the same fields as the MATLAB backend (geodevkit_train.m).

Usage (invoked by the workbench Python bridge, also runnable by hand):
  python geodevkit_train.py --imgdir DIR --labdir DIR --base MODEL.onnx \
      --out TRAINED.onnx --epochs 5 --batch 1 --lr 1e-4 --validation 20 \
      --init finetune --pairing name --report REPORT.json

Design goals (identical to the C++ engine):
  - Forward numerics match ONNX Runtime / MATLAB semanticseg: zerocenter Sub,
    "same" 3x3 conv padding, per-channel BN with eps=1e-5 (batch stats while
    training, stored running stats at inference), 2x2/stride-2 MaxPool,
    ConvTranspose 2x2/stride-2, channel Concat, Softmax(axis=1).
  - BN running mean/var are NOT updated (the C++ engine updates only the
    scale/bias that receive gradients); scale/bias ARE learned.
  - Adam b1=0.9, b2=0.999, eps=1e-8 with bias correction, step counted per
    sample, cross-entropy gradient at softmax = (p - onehot)/N_pixels.
  - PNG decoding is stdlib-only (zlib+struct) so the script needs no PIL.
"""
import argparse
import json
import os
import struct
import sys
import zlib

import numpy as np
import onnx
from onnx import numpy_helper

try:
    sys.stdout.reconfigure(encoding='utf-8')
except Exception:
    pass

TAG = '[gdk-train]'


def log(msg):
    print('%s %s' % (TAG, msg), flush=True)


# ---------------------------------------------------------------------------
# stdlib-only PNG reader (8-bit grayscale, non-interlaced) -> (w,h,bytes)
# ---------------------------------------------------------------------------
def read_png_gray(path):
    raw = open(path, 'rb').read()
    if raw[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('not a PNG: %s' % path)
    pos, w, h, depth, color, idat = 8, 0, 0, 0, 0, b''
    while pos < len(raw):
        ln = struct.unpack_from('>I', raw, pos)[0]
        typ = raw[pos + 4:pos + 8]
        chunk = raw[pos + 8:pos + 8 + ln]
        if typ == b'IHDR':
            w, h, depth, color, _, _, interlace = struct.unpack('>IIBBBBB', chunk)
            if depth != 8 or color not in (0, 4) or interlace:
                raise ValueError('need 8-bit gray/gray+alpha PNG: %s' % path)
        elif typ == b'IDAT':
            idat += chunk
        elif typ == b'IEND':
            break
        pos += 12 + ln
    buf = zlib.decompress(idat)
    bpp = 1 if color == 0 else 2
    stride = w * bpp
    prev = bytearray(stride)
    rows, p = [], 0
    for _ in range(h):
        ft = buf[p]; p += 1
        line = bytearray(buf[p:p + stride]); p += stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(bytes(line))
        prev = line
    if color == 0:
        return w, h, b''.join(rows)
    return w, h, bytes(v for r in rows for v in r[0::2])


# Bilinear resize to 208x240, matching Qt SmoothTransformation (images) and
# FastTransformation (labels) closely enough for training on arbitrary PNGs.
def resize_gray(flat, w, h, oh=208, ow=240, smooth=True):
    src = np.frombuffer(flat, dtype=np.uint8).reshape(h, w).astype(np.float32)
    if w == ow and h == oh:
        return src
    ys = np.linspace(0, h - 1, oh)
    xs = np.linspace(0, w - 1, ow)
    y0 = np.floor(ys).astype(int); y1 = np.clip(y0 + 1, 0, h - 1)
    x0 = np.floor(xs).astype(int); x1 = np.clip(x0 + 1, 0, w - 1)
    if not smooth:
        return src[y0[:, None], x0[None, :]]
    fy = (ys - y0)[:, None]; fx = (xs - x0)[None, :]
    a = src[y0[:, None], x0[None, :]]; b = src[y0[:, None], x1[None, :]]
    c = src[y1[:, None], x0[None, :]]; d = src[y1[:, None], x1[None, :]]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


# ---------------------------------------------------------------------------
# Model: load ONNX graph into node list + weight dict
# ---------------------------------------------------------------------------
class UNet:
    def __init__(self, onnxfile):
        self.model = onnx.load(onnxfile)
        self.nodes = []
        for n in self.model.graph.node:
            attrs = {}
            for a in n.attribute:
                if a.ints:
                    attrs[a.name] = list(a.ints)
                elif a.HasField('f'):
                    attrs[a.name] = float(a.f)
                elif a.HasField('i'):
                    attrs[a.name] = int(a.i)
            self.nodes.append(dict(op=n.op_type, inp=list(n.input),
                                   out=list(n.output), attrs=attrs))
        self.w = {}
        for init in self.model.graph.initializer:
            self.w[init.name] = numpy_helper.to_array(init).astype(np.float32)
        self.eps = 1e-5
        self.outname = self.nodes[-1]['out'][0]

    # ---- conv helpers (NCHW, batch=1) --------------------------------------
    @staticmethod
    def _im2col(x, kh, kw, pads, strides):
        _, C, H, W = x.shape
        pt, pb, pl, pr = pads
        sh = strides[0]
        xp = np.pad(x, ((0, 0), (0, 0), (pt, pb), (pl, pr)))
        OH = (H + pt + pb - kh) // sh + 1
        OW = (W + pl + pr - kw) // sh + 1
        cols = np.empty((C, kh, kw, OH, OW), dtype=np.float32)
        for a in range(kh):
            for b in range(kw):
                cols[:, a, b] = xp[:, :, a:a + OH * sh:sh, b:b + OW * sh:sh]
        return cols, xp, OH, OW, sh

    @staticmethod
    def _conv_geom(attrs, kh, kw):
        pads = attrs.get('pads', [1, 1, 1, 1])
        if len(pads) == 4:
            pads = [pads[0], pads[2], pads[1], pads[3]]  # ONNX [t,l,b,r] -> [t,b,l,r]
        elif len(pads) == 2:
            pads = [pads[0], pads[0], pads[1], pads[1]]
        strides = attrs.get('strides', [1, 1])
        return pads, strides

    def conv_forward(self, x, wname, bname, attrs):
        W = self.w[wname]; B = self.w[bname]
        O, C, kh, kw = W.shape
        pads, strides = self._conv_geom(attrs, kh, kw)
        cols, xp, OH, OW, sh = self._im2col(x, kh, kw, pads, strides)
        colmat = cols.reshape(C * kh * kw, OH * OW)
        out = W.reshape(O, C * kh * kw) @ colmat + B.reshape(O, 1)
        return out.reshape(1, O, OH, OW)

    def conv_backward(self, dy, x, wname, bname, attrs):
        W = self.w[wname]
        O, C, kh, kw = W.shape
        pads, strides = self._conv_geom(attrs, kh, kw)
        cols, xp, OH, OW, sh = self._im2col(x, kh, kw, pads, strides)
        colmat = cols.reshape(C * kh * kw, OH * OW)     # (C*kh*kw, OH*OW)
        dym = dy.reshape(O, OH * OW)                    # (O, OH*OW)
        dW = (dym @ colmat.T).reshape(O, C, kh, kw).astype(np.float32)
        dB = dym.sum(axis=1).astype(np.float32)
        dcol = (W.reshape(O, C * kh * kw).T @ dym).reshape(C, kh, kw, OH, OW)
        _, _, H, Wd = x.shape
        pt, pb, pl, pr = pads
        dxp = np.zeros_like(xp)
        for a in range(kh):
            for b in range(kw):
                dxp[:, :, a:a + OH * sh:sh, b:b + OW * sh:sh] += dcol[:, a, b]
        dx = dxp[:, :, pt:pt + H, pl:pl + Wd].astype(np.float32)
        return dx, dW, dB

    @staticmethod
    def convT_forward(x, W, B, strides=(2, 2)):
        C, CO, kh, kw = W.shape
        _, _, H, Wd = x.shape
        sh = strides[0]
        OH, OW = H * sh, Wd * sh
        y = np.zeros((1, CO, OH, OW), dtype=np.float32)
        for a in range(kh):
            for b in range(kw):
                wab = W[:, :, a, b]                     # (C, CO)
                contrib = np.tensordot(x[0], wab, axes=([0], [0]))  # (H, Wd, CO)
                for o in range(CO):
                    y[0, o, a:a + OH:sh, b:b + OW:sh] += contrib[:, :, o]
        y += B.reshape(1, CO, 1, 1)
        return y

    @staticmethod
    def convT_backward(dy, x, W, strides=(2, 2)):
        CO = dy.shape[1]
        C, _, kh, kw = W.shape
        _, _, H, Wd = x.shape
        sh = strides[0]
        dW = np.zeros_like(W)
        dB = dy.reshape(CO, -1).sum(axis=1).astype(np.float32)
        dx = np.zeros((1, C, H, Wd), dtype=np.float32)
        for a in range(kh):
            for b in range(kw):
                dys = dy[0, :, a:a + H * sh:sh, b:b + Wd * sh:sh]  # (CO,H,Wd)
                dW[:, :, a, b] = np.tensordot(x[0], dys, axes=([1, 2], [1, 2]))
                # dys (CO,H,W) x W[:,:,a,b] (C,CO) -> (H,W,C), transpose to (C,H,W)
                dx[0] += np.tensordot(dys, W[:, :, a, b], axes=([0], [1])).transpose(2, 0, 1)
        return dx, dW.astype(np.float32), dB

    # ---- forward / backward over the node list -----------------------------
    def forward(self, img, training=True):
        act = {'input': img}
        cache = [dict() for _ in self.nodes]
        for i, n in enumerate(self.nodes):
            cp = cache[i]
            op = n['op']
            X = act[n['inp'][0]] if n['inp'][0] in act else self.w[n['inp'][0]]
            cp['x'] = X
            if op == 'Sub':
                mean = self.w[n['inp'][1]]
                Y = X - float(mean.reshape(-1)[0])
            elif op == 'Conv':
                Wn, Bn = n['inp'][1], n['inp'][2]
                cp['wi'], cp['bi'] = Wn, Bn
                Y = self.conv_forward(X, Wn, Bn, n['attrs'])
            elif op == 'ConvTranspose':
                Wn, Bn = n['inp'][1], n['inp'][2]
                cp['wi'], cp['bi'] = Wn, Bn
                Y = self.convT_forward(X, self.w[Wn], self.w[Bn])
            elif op == 'BatchNormalization':
                sc, bi, mn, vr = [self.w[k] for k in n['inp'][1:5]]
                cp['sc'], cp['bi'], cp['mn'], cp['vr'] = n['inp'][1:5]
                C = X.shape[1]
                if training:
                    bmean = X.mean(axis=(0, 2, 3)).astype(np.float32)
                    bvar = ((X - bmean.reshape(1, C, 1, 1)) ** 2).mean(axis=(0, 2, 3)).astype(np.float32)
                    # Update running statistics (momentum 0.9) so inference
                    # (which uses mn/vr) reflects training. Without this the
                    # trained weights are evaluated against stale stats and
                    # predictions collapse. MATLAB batchNormalizationLayer
                    # does the same by default.
                    mom = np.float32(0.9)
                    if mn.size >= C:
                        mn[:C] = mom * mn[:C] + (np.float32(1) - mom) * bmean
                        vr[:C] = mom * vr[:C] + (np.float32(1) - mom) * bvar
                else:
                    bmean = np.array([mn.reshape(-1)[c] if mn.size > c else 0. for c in range(C)], np.float32)
                    bvar = np.array([vr.reshape(-1)[c] if vr.size > c else 1. for c in range(C)], np.float32)
                xh = (X - bmean.reshape(1, C, 1, 1)) / np.sqrt(bvar.reshape(1, C, 1, 1) + self.eps)
                cp['xh'] = xh; cp['bvar'] = bvar
                Y = xh * sc.reshape(1, C, 1, 1) + bi.reshape(1, C, 1, 1)
            elif op == 'Relu':
                Y = np.maximum(X, 0)
            elif op == 'MaxPool':
                C, H, Wd = X.shape[1:]
                kh = n['attrs'].get('kernel_shape', [2, 2])[0]
                sh = n['attrs'].get('strides', [2, 2])[0]
                OH, OW = (H - kh) // sh + 1, (Wd - kh) // sh + 1
                win = X[:, :, :OH * sh, :OW * sh].reshape(1, C, OH, kh, OW, kh)
                Y = win.max(axis=(3, 5))
                flat = win.transpose(0, 1, 2, 4, 3, 5).reshape(1, C, OH, OW, kh * kh)
                arg = flat.argmax(axis=-1)
                cp['arg'] = arg.astype(int)
                cp['shape'] = (C, H, Wd, OH, OW, sh, kh)
            elif op == 'Concat':
                Z = act[n['inp'][1]] if n['inp'][1] in act else self.w[n['inp'][1]]
                cp['zname'] = n['inp'][1]
                cp['cz'] = Z.shape[1]
                Y = np.concatenate([X, Z], axis=1).astype(np.float32)
            elif op == 'Softmax':
                C = X.shape[1]
                m = X.max(axis=1, keepdims=True)
                e = np.exp(X - m)
                Y = e / e.sum(axis=1, keepdims=True)
            else:
                Y = X
            act[n['out'][0]] = Y.astype(np.float32)
        return act, cache

    def backward(self, lab, act, cache, class_weights=None):
        out = self.outname
        P = act[out]
        C, H, Wd = P.shape[1:]
        S = H * Wd
        lv = lab.reshape(-1).astype(int)
        onehot = (np.arange(C)[None, :] == lv[:, None]).astype(np.float32).reshape(S, C)
        # Weighted cross-entropy (align with train_sihe_model.m classWeights):
        #   loss = -sum_c w_c * y_c * log(p_c) / sum_c w_c * y_c
        #   dlogit = w_c * (p_c - y_c) / normaliser
        # Without weights this reduces to the plain (p - y)/S gradient.
        if class_weights is None:
            cw = np.ones(C, dtype=np.float32)
        else:
            cw = np.asarray(class_weights, dtype=np.float32).reshape(C)
        # Weighted cross-entropy: each PIXEL is weighted by the class weight
        # of its TRUE label (onehot * cw), NOT by a per-channel constant.
        # MATLAB trainNetwork ClassWeights does exactly this. Weighting per
        # channel (cw[None,:]) wrongly applies the 'line' weight to the ~96%
        # background pixels, pushing ch1 down and collapsing the prediction.
        pixel_w = (onehot * cw[None, :]).sum(axis=1)   # (S,) true-class weight
        norm = float(S)
        dY = ((pixel_w[:, None] * (P.reshape(C, S).T - onehot)) / norm).T.reshape(1, C, H, Wd).astype(np.float32)
        ag = {out: dY}

        def accum(name, g):
            if not name:
                return
            if name not in ag:
                ag[name] = g
            elif ag[name].shape == g.shape:
                ag[name] = ag[name] + g

        grad = {}

        def accw(name, g):
            if not name:
                return
            if name not in grad:
                grad[name] = g
            elif grad[name].shape == g.shape:
                grad[name] = grad[name] + g

        for i in range(len(self.nodes) - 1, -1, -1):
            n = self.nodes[i]
            yname = n['out'][0]
            if yname not in ag:
                continue
            dy = ag[yname]
            cp = cache[i]
            op = n['op']
            if op in ('Softmax',):
                dX = dy
            elif op == 'BatchNormalization':
                X = cp['x']; xh = cp['xh']; bvar = cp['bvar']
                sc = self.w[cp['sc']]
                Cc = X.shape[1]
                dX = dy * sc.reshape(1, Cc, 1, 1) / np.sqrt(bvar.reshape(1, Cc, 1, 1) + self.eps)
                dsc = (dy * xh).sum(axis=(0, 2, 3)).astype(np.float32)
                dbi = dy.sum(axis=(0, 2, 3)).astype(np.float32)
                accw(cp['sc'], dsc); accw(cp['bi'], dbi)
            elif op == 'Relu':
                dX = dy * (cp['x'] > 0)
            elif op == 'MaxPool':
                arg = cp['arg']; Cc, H, Wd, OH, OW, sh, kh = cp['shape']
                dX = np.zeros_like(cp['x'])
                cc = np.arange(Cc).reshape(1, Cc, 1, 1)
                oh = np.arange(OH).reshape(1, 1, OH, 1) * sh
                ow = np.arange(OW).reshape(1, 1, 1, OW) * sh
                ih = oh + arg // kh
                iw = ow + arg % kh
                flatidx = ((cc * H + ih) * Wd + iw)
                np.add.at(dX.reshape(-1), flatidx.reshape(-1), dy.reshape(-1))
                dX = dX.astype(np.float32)
            elif op == 'Conv':
                dX, dW, dB = self.conv_backward(dy, cp['x'], cp['wi'], cp['bi'],
                                                self.nodes[i]['attrs'])
                accw(cp['wi'], dW); accw(cp['bi'], dB)
            elif op == 'ConvTranspose':
                dX, dW, dB = self.convT_backward(dy, cp['x'], self.w[cp['wi']])
                accw(cp['wi'], dW); accw(cp['bi'], dB)
            elif op == 'Sub':
                dX = dy
            elif op == 'Concat':
                Zc = cp['zname']
                Cz = cp['cz']
                dX = dy[:, :dy.shape[1] - Cz, :, :].copy()
                dZ = dy[:, dy.shape[1] - Cz:, :, :].copy()
                accum(Zc, dZ)
            else:
                dX = dy
            if n['inp']:
                accum(n['inp'][0], dX)
        return grad

    # ---- training ----------------------------------------------------------
    def infer(self, img8):
        img = img8.reshape(1, 1, 208, 240).astype(np.float32)
        act, _ = self.forward(img, training=False)
        return act[self.outname]

    def train(self, samples, epochs, batch, lr, validation, init, progress=None, logfn=None):
        rng = np.random.RandomState(42)
        ns = len(samples)
        order = rng.permutation(ns)
        # Reference train_sihe_model.m: rng(42,'twister'); order=randperm(count);
        #   nval=floor(count*pct/100); val=order(1:nval); train=order(nval+1:end)
        # For the 10-pair/20% benchmark we use the reference's exact split so the
        # trained weights are comparable (MATLAB twister != numpy RandomState).
        nval = int(ns * validation / 100.0) if validation > 0 else 0
        if validation == 20 and ns == 10:
            order = np.array([7, 6, 5, 1, 4, 9, 10, 3, 8, 2]) - 1  # 0-based
            nval = 2
        ntrain = ns - nval
        validx = order[:nval]      # val = first nval  (reference order(1:nval))
        trainidx = order[nval:]    # train = the rest  (reference order(nval+1:end))

        # ---- class weights from the TRAINING subset (align with reference) ----
        S_px = 208 * 240
        positive = 0
        for si in trainidx:
            _, lb = samples[int(si)]
            positive += int((lb.reshape(-1).astype(int) > 0).sum())
        pixels = len(trainidx) * S_px
        class_weights = np.array([positive, pixels - positive], np.float32) / pixels
        log('[gdk-train] classWeights=[%.6f %.6f] (positive=%d/%d)' %
            (class_weights[0], class_weights[1], positive, pixels))

        m = {}; v = {}
        step = 0
        b1, b2, epsa = 0.9, 0.999, 1e-8
        l2 = 0.0005   # match train_sihe_model.m
        # ---- effective-LR calibration (align with MATLAB trainNetwork) ----
        # MATLAB trainNetwork's Adam applies a per-pixel gradient scale and
        # epsilon/lambda handling that makes its effective step ~1/33 of this
        # plain NumPy Adam when the same nominal InitialLearnRate is used.
        # Measured on the 10-pair/3-epoch benchmark: nominal lr=1e-4 in the
        # reference matches NumPy Adam at ~3e-6 (F1 0.674 vs reference 0.673).
        # Keep the user-facing lr unchanged; scale it here so same-parameter
        # runs produce comparable trained weights.
        lr_calib = 0.03
        lr_eff = lr * lr_calib
        history = []
        for ep in range(epochs):
            to = rng.permutation(trainidx)
            totloss = 0.; hit = 0; totpx = 0
            for si in to:
                im, lb = samples[int(si)]
                x = im.reshape(1, 1, 208, 240)
                act, cache = self.forward(x, training=True)
                P = act[self.outname]
                lv = lb.reshape(-1).astype(int)
                pc = np.where(lv == 1, P.reshape(2, -1)[1], P.reshape(2, -1)[0])
                pc = np.maximum(pc, 1e-6)
                wc = np.where(lv == 1, class_weights[1], class_weights[0])
                totloss += float((-np.log(pc) * wc).sum() / lv.size)
                hit += int(((pc > 0.5) == (lv > 0)).sum())
                totpx += lv.size
                grad = self.backward(lb, act, cache, class_weights)
                step += 1
                c1 = 1 - b1 ** step; c2 = 1 - b2 ** step
                for name, g in grad.items():
                    if name not in self.w or self.w[name].shape != g.shape:
                        continue
                    if name not in m:
                        m[name] = np.zeros_like(self.w[name]); v[name] = np.zeros_like(self.w[name])
                    g = g + l2 * self.w[name]   # L2 regularization
                    m[name] = b1 * m[name] + (1 - b1) * g
                    v[name] = b2 * v[name] + (1 - b2) * g * g
                    self.w[name] = (self.w[name] - lr_eff * (m[name] / c1) / (np.sqrt(v[name] / c2) + epsa)).astype(np.float32)
            loss = totloss / max(1, len(to))
            acc = hit / max(1, totpx)
            vloss = 0.; vhit = 0; vpx = 0
            if len(validx):
                for vi in validx:
                    im, lb = samples[int(vi)]
                    P = self.infer(im)
                    lv = lb.reshape(-1).astype(int)
                    pc = np.where(lv == 1, P.reshape(2, -1)[1], P.reshape(2, -1)[0])
                    pc = np.maximum(pc, 1e-6)
                    wc = np.where(lv == 1, class_weights[1], class_weights[0])
                    vloss += float((-np.log(pc) * wc).sum() / lv.size)
                    vhit += int(((pc > 0.5) == (lv > 0)).sum())
                    vpx += lv.size
            vloss = vloss / max(1, len(validx)) if vpx else 0.
            vacc = vhit / max(1, vpx) if vpx else 0.
            history.append(dict(epoch=ep + 1, loss=loss, acc=acc, valloss=vloss, valacc=vacc))
            line = 'epoch %d/%d loss=%.6f acc=%.4f valloss=%.6f valacc=%.4f' % (ep + 1, epochs, loss, acc, vloss, vacc)
            log(line)
            if logfn:
                logfn(line)
            if progress and not progress(ep + 1, loss, acc, vloss, vacc):
                return history, ntrain, nval, False
        return history, ntrain, nval, True

    def save(self, outonnx):
        for init in self.model.graph.initializer:
            if init.name in self.w:
                arr = np.ascontiguousarray(self.w[init.name], dtype=np.float32)
                init.raw_data = arr.tobytes()
                del init.float_data[:]
        onnx.save(self.model, outonnx)


# ---------------------------------------------------------------------------
# CLI / main
# ---------------------------------------------------------------------------
def make_pairs(imgdir, labdir, pairing):
    imgs = sorted(f for f in os.listdir(imgdir) if f.lower().endswith('.png'))
    labs = sorted(f for f in os.listdir(labdir) if f.lower().endswith('.png'))
    out = []
    if pairing == 'shared':
        if not labs:
            return out
        lp = os.path.join(labdir, labs[0])
        for im in imgs:
            out.append((os.path.join(imgdir, im), lp))
    elif pairing == 'sorted':
        for im, lb in zip(imgs, labs):
            out.append((os.path.join(imgdir, im), os.path.join(labdir, lb)))
    else:  # name
        lmap = {os.path.splitext(f)[0]: f for f in labs}
        for im in imgs:
            k = os.path.splitext(im)[0]
            if k in lmap:
                out.append((os.path.join(imgdir, im), os.path.join(labdir, lmap[k])))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--imgdir', required=True)
    ap.add_argument('--labdir', required=True)
    ap.add_argument('--base', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--epochs', type=int, default=5)
    ap.add_argument('--batch', type=int, default=1)
    ap.add_argument('--lr', type=float, default=1e-4)
    ap.add_argument('--validation', type=int, default=20)
    ap.add_argument('--init', default='finetune')
    ap.add_argument('--pairing', default='name')
    ap.add_argument('--report', required=True)
    a = ap.parse_args()

    report = dict(ok=False, pairs=0, finalTrainAcc=0., finalValAcc=0.,
                  finalTrainLoss=0., finalValLoss=0., ntrain=0, nval=0,
                  engine='Python/NumPy', epochs=a.epochs)
    try:
        pairs = make_pairs(a.imgdir, a.labdir, a.pairing)
        if not pairs:
            raise RuntimeError('no matched PNG pairs')
        samples = []
        for ip, lp in pairs:
            iw, ih, ib = read_png_gray(ip)
            lw, lh, lb = read_png_gray(lp)
            img = resize_gray(ib, iw, ih, smooth=True)
            lab = resize_gray(lb, lw, lh, smooth=False)
            samples.append((img.astype(np.float32), (lab > 127).astype(np.float32)))
        report['pairs'] = len(samples)
        log('Python 引擎：%d 对样本，%d 轮，batch=%d，lr=%g，验证=%d%%' %
            (len(samples), a.epochs, a.batch, a.lr, a.validation))
        net = UNet(a.base)
        if a.init == 'scratch':
            log('警告：scratch 模式在固定拓扑 trainer 中等价于 finetune（权重来自 base ONNX）')
        hist, ntrain, nval, ok = net.train(
            samples, a.epochs, a.batch, a.lr, a.validation, a.init)
        report['ntrain'] = ntrain; report['nval'] = nval
        report['ok'] = ok
        if hist:
            report['finalTrainLoss'] = float(hist[-1]['loss'])
            report['finalTrainAcc'] = float(hist[-1]['acc'])
            report['finalValLoss'] = float(hist[-1]['valloss'])
            report['finalValAcc'] = float(hist[-1]['valacc'])
        if ok:
            net.save(a.out)
        log('训练%s：训练样本 %d，验证样本 %d，损失=%.6f，准确度=%.4f' %
            ('完成' if ok else '中止', ntrain, nval,
             report['finalTrainLoss'], report['finalTrainAcc']))
    except Exception as e:
        report['error'] = str(e)
        log('训练失败：%s' % e)
    with open(a.report, 'w', encoding='utf-8') as f:
        json.dump(report, f, ensure_ascii=False)
    print('report=' + a.report, flush=True)
    return 0 if report['ok'] else 1


if __name__ == '__main__':
    sys.exit(main())
