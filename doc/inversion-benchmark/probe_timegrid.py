# -*- coding: utf-8 -*-
"""
探查每口 .wll 中 AI 数组配套的真实时间网格（TWT ms）。
方法：AI 阻抗数组后面紧跟一段连续递增的 float32（值域几百~几千、步长~0.15234ms）
即为时间栅格。用 W1（已知 T0=1065.12, DT=0.15234）验证方法，再套其余井。
"""
import numpy as np
from pathlib import Path

WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
WELLS = {'1': (964157, 8339), '2': (1082037, 8330), '3': (144139, 6527),
         '4': (132803, 6241), '5': (132242, 6685)}

def find_timegrid(fl, ai_idx, n, name):
    # 在 AI 数组结束之后找连续递增、值域 500..3500 的段（时间网格 ms）
    end = ai_idx + n
    best = None
    for start in range(end - 5, min(end + 200, len(fl) - 50)):
        seg = fl[start:start + n]
        seg = seg[np.isfinite(seg)]
        if len(seg) < 100: continue
        d = np.diff(seg)
        incr = np.mean(d > 0)
        if incr > 0.98 and seg.min() > 100 and seg.max() < 4000:
            dt = np.median(d[d > 0])
            cand = (start, seg[0], seg[-1], dt, len(seg))
            if best is None or cand[4] > best[4]:
                best = cand
    if best:
        s, t0, t1, dt, nn = best
        print(' %s AI@%d n=%d -> timegrid@%d  T0=%.2f T1=%.2f DT=%.5f (n=%d)' %
              (name, ai_idx, n, s, t0, t1, dt, nn))
    else:
        print(' %s AI@%d n=%d -> NO timegrid found after; sample after AI:' % (name, ai_idx, n))
        print('   ', np.round(fl[end:end+15], 3))

for num, (idx, n) in WELLS.items():
    raw = (WLLDIR / ('OCS-G_05825_%s.wll' % num)).read_bytes()
    fl = np.frombuffer(raw, dtype='>f4', count=len(raw)//4).astype(np.float64)
    find_timegrid(fl, idx, n, 'W'+num)
