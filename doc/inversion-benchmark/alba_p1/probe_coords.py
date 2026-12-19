#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""侦察井坐标 / SEG-Y 道头坐标 / 层位网格(inline,cdp) 三者对应关系"""
import struct, sys
import numpy as np
sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/')
import well_inv_alba as w

BASE = r'E:/AI/workbuddy/2026-12-16-10-31-36/m0_alba_mods/'
OUT  = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
WELLS = ['16_26-5','26-15','26-23','26-A2','26-A5']
NS=151

# 层位网格
hz = np.load(OUT+'horizons.npz')
il, cd = hz['inline'], hz['cdp']
print("horizon grid: inline",il.min(),il.max(),"cdp",cd.min(),cd.max(),"ntr",len(il))

# SEG-Y near 道头 x/y
d=open(BASE+'seismic_near.sgy','rb').read()
ntr=(len(d)-3600)//(240+NS*4)
xs=np.empty(ntr); ys=np.empty(ntr)
for i in range(ntr):
    b=3600+i*(240+NS*4)
    xs[i]=struct.unpack('>i',d[b+72:b+76])[0]
    ys[i]=struct.unpack('>i',d[b+76:b+80])[0]
print("SEG-Y near: ntr",ntr,"x",xs.min(),xs.max(),"y",ys.min(),ys.max())
print("  first 5 (x,y):",list(zip(xs[:5].astype(int),ys[:5].astype(int))))
print("  hor grid first 5 (il,cd):",list(zip(il[:5],cd[:5])))

# 检查 x/y 与 inline/cdp 是否线性相关(同序?)
print("\ncorr(x,inline)=",np.corrcoef(xs,il)[0,1]," corr(x,cdp)=",np.corrcoef(xs,cd)[0,1])
print("corr(y,inline)=",np.corrcoef(ys,il)[0,1]," corr(y,cdp)=",np.corrcoef(ys,cd)[0,1])

# 井坐标
print("\n=== wells ===")
for nm in WELLS:
    wl=w.read_well(BASE+'alba_well_%s_jgw.dat'%nm)
    if wl['x'] is None:
        print(nm,"NO COORD"); continue
    # 最近 SEG-Y 道
    dist2=(xs-wl['x'])**2+(ys-wl['y'])**2
    j=int(np.argmin(dist2))
    print(f"{nm}: x={wl['x']:.0f} y={wl['y']:.0f} -> nearest trace {j} (x={xs[j]:.0f},y={ys[j]:.0f},dist={np.sqrt(dist2[j]):.0f}) "
          f"inline={il[j]} cdp={cd[j]}")
    print(f"    well time range: {wl['time'].min():.3f}~{wl['time'].max():.3f}s")
