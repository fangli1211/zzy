#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""第二阶段: 定位层名偏移, 反推每个层位数据块边界"""
import struct, sys, re
import numpy as np

path = sys.argv[1] if len(sys.argv) > 1 else r"E:/AI/workbuddy/2026-12-16-10-31-36/jason_proj/Alba_ava/JASON_DATA/input.hor"
b = open(path,'rb').read()
n_hor = struct.unpack_from('>I',b,0)[0]
n_trc = struct.unpack_from('>I',b,4)[0]
print("size",len(b),"n_hor",n_hor,"n_trc",n_trc)

# 找所有可打印串及其偏移
for m in re.finditer(rb'[ -~]{4,}', b):
    s=m.group().decode('ascii','ignore')
    if any(k in s for k in ['Oligo','Blue','Marker','marker','100ms','base','Base','time','Time','ms']):
        print(f"  str @ {m.start()}: '{s}'")

data_off = 8 + n_trc*8
print("data_off",data_off)
# 数据区首 96 字节 hex
print("head hex:", b[data_off:data_off+96].hex(' '))
# 尝试 int32 看
print("as i32:", struct.unpack_from('>24i', b, data_off))
# 尝试 float32 看
print("as f32:", [round(x,4) for x in struct.unpack_from('>24f', b, data_off)])

# 数据区尾部 hex (层名之前)
tail_start = len(b)-256
print("tail hex:", b[tail_start:].hex(' '))
