#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""侦察 Jason .hor 层位私有二进制结构（只读）"""
import struct, sys, os
import numpy as np

path = sys.argv[1] if len(sys.argv) > 1 else r"E:/AI/workbuddy/2026-12-16-10-31-36/jason_proj/Alba_ava/JASON_DATA/input.hor"
b = open(path, 'rb').read()
print("file:", path, "size:", len(b))

u32 = lambda off: struct.unpack_from('>I', b, off)[0]
i32 = lambda off: struct.unpack_from('>i', b, off)[0]
f32 = lambda off: struct.unpack_from('>f', b, off)[0]

n_hor = u32(0)
n_trc = u32(4)
print("n_hor(?) =", n_hor, " n_trc =", n_trc)

# 打印前若干道索引
idx_off = 8
pairs = []
for i in range(min(n_trc, 8)):
    il = i32(idx_off + i*8)
    cr = i32(idx_off + i*8 + 4)
    pairs.append((il, cr))
print("first pairs:", pairs)
# 检查索引是否连续
# 交错存储: (inline, cdp) 对
raw = np.frombuffer(b, dtype='>i4', count=n_trc*2, offset=idx_off).reshape(-1,2)
ils, crs = raw[:,0], raw[:,1]
print("inline range:", ils.min(), ils.max(), "unique:", len(np.unique(ils)))
print("cdp range:", crs.min(), crs.max(), "unique:", len(np.unique(crs)))
print("cdp monotonic:", np.all(np.diff(crs)==1), "inline monotonic:", np.all(np.diff(ils)>=0))

data_off = idx_off + n_trc*8
print("data_off =", data_off, " remaining =", len(b)-data_off)

# 剩余字节按 4 字节 float 看
rem = np.frombuffer(b, dtype='>f4', offset=data_off)
print("remaining floats:", len(rem), " = n_trc*n_hor ?", n_trc*n_hor, " ratio:", len(rem)/(n_trc*n_hor))
# 前 20 个 float
print("first 20 floats:", np.round(rem[:20],3))
# 统计
print("float min/max:", np.nanmin(rem), np.nanmax(rem))
print("finite frac:", np.mean(np.isfinite(rem)))

# 尝试按 n_hor 层切分
per = len(rem)//n_hor
print("per-horizon floats (floor) =", per, " n_trc =", n_trc, " diff =", per-n_trc)
for h in range(n_hor):
    seg = rem[h*per:(h+1)*per]
    fin = seg[np.isfinite(seg)]
    print(f"  hor{h}: n={len(seg)} finite={len(fin)} mean={fin.mean() if len(fin) else float('nan'):.2f} "
          f"min={fin.min() if len(fin) else float('nan'):.2f} max={fin.max() if len(fin) else float('nan'):.2f}")

# 搜索可打印 ASCII 字符串(层名), 通常在文件尾部
import re
ascii_runs = re.findall(rb'[ -~]{4,}', b)
print("ASCII runs (last 30):", [s.decode('ascii','ignore') for s in ascii_runs[-30:]])
