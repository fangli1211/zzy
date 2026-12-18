# -*- coding: utf-8 -*-
"""
频带诊断：-220ms 时移究竟来自低频(D2T/趋势错配)还是全频带(时间基准错)？
方法：把真值 AI 与反演体 AI 都分离成 低频(<4Hz) 与 带限(4-40Hz)，
分别对各自做 ±250ms 时移相关。若带限段时移≈0 而低频段时移≈-220ms，
则时移是低频趋势问题(可修)；若带限段也≈-220ms，则是整体时间轴错位。
"""
import numpy as np
from pathlib import Path

ROOT = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
INV = ROOT / 'inversion_compare' / 'amberjack_W1_P2timeai' / 'inv_ai.f32'
NINL, NCRL, NZ = 166, 265, 1001
IL0, CR0 = 2171, 6005
T0, DT = 0.5, 0.002
FT2M = 3.28084
OUT_DT = 2.0
WELLS = {
    '1': (2244, 6187, 964157, 8339, 972498),
    '2': (2216, 6156, 1082037, 8330, 1090369),
    '3': (2261, 6101, 144139, 6527, 150668),
    '4': (2280, 6190, 132803, 6241, 139046),
    '5': (2266, 6147, 132242, 6685, 138929),
}
vol = np.fromfile(str(INV), dtype='<f4').reshape((NINL, NCRL, NZ))
zt_ms = (T0 + np.arange(NZ) * DT) * 1000.0

def well_truth(num, idx, count, tgidx):
    raw = (WLLDIR / ('OCS-G_05825_%s.wll' % num)).read_bytes()
    fl = np.frombuffer(raw, dtype='>f4', count=len(raw)//4)
    ai = fl[idx:idx+count].astype(np.float64)*FT2M
    tfine = fl[tgidx:tgidx+count].astype(np.float64)
    twt = np.arange(tfine[0], tfine[-1], OUT_DT)
    return twt, np.interp(twt, tfine, ai)

def bandpass(x, dt_ms, lo, hi):
    """理想带通(FFT)：保留 lo..hi Hz"""
    n = len(x); f = np.fft.rfftfreq(n, dt_ms/1000.0)
    X = np.fft.rfft(x)
    mask = (f >= lo) & (f <= hi)
    Y = np.zeros_like(X); Y[mask] = X[mask]
    return np.fft.irfft(Y, n)

def lowpass(x, dt_ms, hi):
    n=len(x); f=np.fft.rfftfreq(n, dt_ms/1000.0); X=np.fft.rfft(x)
    Y=np.zeros_like(X); Y[f<=hi]=X[f<=hi]
    return np.fft.irfft(Y,n)

def best_shift(pred_band, pred_t, truth_band, truth_t, shifts):
    """pred 在 pred_t 时间轴；truth 在 truth_t。给 truth 加 sh 去查 pred。"""
    out=[]
    for sh in shifts:
        pv = np.interp(truth_t+sh, pred_t, pred_band)
        ok = np.isfinite(pv)&np.isfinite(truth_band)
        if ok.sum()<30: continue
        c=np.corrcoef(truth_band[ok], pv[ok])[0,1]
        out.append((c, sh))
    if not out: return None
    return max(out)

shifts = np.arange(-250, 250.1, 2)
print('井   频段       best_corr  shift')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg = WELLS[num]
    twt, truth = well_truth(num, idx, n, tg)
    # 对齐到统一 2ms 网格：用 zt_ms 上真值窗口
    truth_on_z = np.interp(zt_ms, twt, truth)
    pred = vol[il-IL0, cr-CR0, :].astype(np.float64)
    tag = '注入' if num=='1' else '盲  '
    # 低频 (<4Hz)：log AI 的低频（趋势）
    ltruth = lowpass(np.log(truth_on_z), 2.0, 4.0)
    lpred  = lowpass(np.log(pred), 2.0, 4.0)
    # 带限 (4-40Hz)：log AI 的反射信息
    btruth = bandpass(np.log(truth_on_z), 2.0, 4.0, 40.0)
    bpred  = bandpass(np.log(pred), 2.0, 4.0, 40.0)
    # 用各井真值有效窗口限制
    m = (zt_ms>=twt[0])&(zt_ms<=twt[-1])
    for bname, tb, pb in [('低频',ltruth,lpred),('带限',btruth,bpred)]:
        # pred 与 truth 都在 zt_ms 网格上，只在窗口 m 内比较
        r = best_shift(pb[m], zt_ms[m], tb[m], zt_ms[m], shifts)
        if r: print(' W%s %s %s  corr=%.3f  shift=%+.0fms' % (num, tag, bname, r[0], r[1]))
