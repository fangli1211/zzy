#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Jason .hor 层位解码器 —— 正式版
产出: horizons.npz  (inline, cdp, 4个层位TWT秒)
"""
import struct, re
import numpy as np

PATH = r"E:/AI/workbuddy/2026-12-16-10-31-36/jason_proj/Alba_ava/JASON_DATA/input.hor"
OUT  = r"E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/horizons.npz"

b = open(PATH,'rb').read()
n_hor = struct.unpack_from('>I',b,0)[0]
n_trc = struct.unpack_from('>I',b,4)[0]

# 道索引 (inline, cdp)
raw = np.frombuffer(b, dtype='>i4', count=n_trc*2, offset=8).reshape(-1,2)
inline, cdp = raw[:,0], raw[:,1]

# 层名偏移与块尾
names=[]
for m in re.finditer(rb'[ -~]{4,}', b):
    s=m.group().decode('ascii','ignore').lstrip('~$')
    if any(k in s for k in ['Oligo','Blue','Marker','marker','100ms']):
        names.append((m.start(), s))
names.sort()
ends = [names[i+1][0] for i in range(len(names)-1)] + [len(b)]

def read_block(end, nshift=0):
    """从块尾反推 n_trc 个 BE float, nshift 微调起点"""
    dstart = end - n_trc*4 + nshift
    if dstart < 0 or dstart + n_trc*4 > len(b):
        return np.full(n_trc, np.nan)
    return np.frombuffer(b, dtype='>f4', count=n_trc, offset=dstart).astype(np.float64)

# 逐层解码, 对异常层微调 shift
horizons = {}
for i,(off,nm) in enumerate(names):
    end = ends[i]
    best=None
    for sh in range(-4,5):
        v = read_block(end, sh)
        fin = v[np.isfinite(v)]
        if len(fin)==0: continue
        # 合理 TWT 判据: 1.0~3.0s
        score = np.mean((fin>1.0)&(fin<3.0))
        if best is None or score>best[0]:
            best=(score, sh, v)
    score, sh, v = best
    v[~np.isfinite(v)] = np.nan
    horizons[nm] = v
    print(f"{nm}: shift={sh:+d} valid_twt%={score*100:.1f} "
          f"mean={np.nanmean(v):.4f}s range=[{np.nanmin(v):.3f},{np.nanmax(v):.3f}]")

np.savez(OUT, inline=inline, cdp=cdp,
         Base_Oligocene=horizons['Base_Oligocene'],
         Blue_Marker=horizons['Blue_Marker'],
         BaseOlig_m100=horizons.get('BaseOlig-100ms', np.full(n_trc, np.nan)),
         Bluemarker_p100=horizons['Bluemarker+100ms'])
print("saved:", OUT)

# 层位厚度统计
h1=horizons['Base_Oligocene']; h2=horizons['Blue_Marker']; h4=horizons['Bluemarker+100ms']
thick=h2-h1
print(f"Oligocene->BlueMarker thickness: mean={np.nanmean(thick)*1000:.1f}ms "
      f"std={np.nanstd(thick)*1000:.1f}ms range=[{np.nanmin(thick)*1000:.0f},{np.nanmax(thick)*1000:.0f}]ms")

# 与反演时间窗 (1.612~2.200s) 的关系
print("inversion window 1.612~2.200s")
for nm,v in horizons.items():
    print(f"  {nm}: {np.nanmean(v):.3f}s")
