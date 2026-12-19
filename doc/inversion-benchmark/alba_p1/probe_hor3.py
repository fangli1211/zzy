#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""第三阶段: 从每个块尾反推 52693 个 BE float32 层位时间, 验证合理性"""
import struct, sys, re
import numpy as np

path = sys.argv[1] if len(sys.argv) > 1 else r"E:/AI/workbuddy/2026-12-16-10-31-36/jason_proj/Alba_ava/JASON_DATA/input.hor"
b = open(path,'rb').read()
n_hor = struct.unpack_from('>I',b,0)[0]
n_trc = struct.unpack_from('>I',b,4)[0]

# 层名偏移
names=[]
for m in re.finditer(rb'[ -~]{4,}', b):
    s=m.group().decode('ascii','ignore').lstrip('~$')
    if any(k in s for k in ['Oligo','Blue','Marker','marker','100ms']):
        names.append((m.start(), s))
names.sort()
print("names:", names)
# 块尾 = 下一块名起点, 最后一块尾 = 文件末尾
ends = [names[i+1][0] for i in range(len(names)-1)] + [len(b)]
hdrs = []
for i,(off,nm) in enumerate(names):
    end = ends[i]
    dstart = end - n_trc*4
    vals = np.frombuffer(b, dtype='>f4', count=n_trc, offset=dstart)
    fin = vals[np.isfinite(vals)]
    print(f"hor{i} '{nm}': block=[{off},{end}) header={dstart-off}B "
          f"n={len(vals)} min={fin.min():.1f} max={fin.max():.1f} mean={fin.mean():.1f} "
          f"p5={np.percentile(fin,5):.1f} p95={np.percentile(fin,95):.1f} zero%={np.mean(vals==0)*100:.1f}")
    hdrs.append((nm,dstart,vals))
