#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""验证 P1 层位对齐的 C++ 移植与 Python 原型数值等价。
1) 用真实 Alba 层位(前 NTR 道) + 确定性伪随机扰动生成 bridge_in.bin
2) Python numpy 实现与 C++ 完全相同的对齐算法 -> py_out
3) 调 C++ p1_bridge.exe -> cpp_out
4) 对比 max_abs_diff / mean_abs_diff / corr
"""
import struct, subprocess, sys
import numpy as np

WORK = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
CPP  = r'D:/OpendTect/Plugins-Custom/uiGeoDevKit/p1_bridge.exe'
FIN  = WORK + 'bridge_in.bin'
FOUT = WORK + 'bridge_out.bin'

NTR, NZ, NP = 300, 151, 3
T0, DT, ALPHA, NTAU = 1.612, 0.004, 0.5, 80

# 真实层位
hz = np.load(WORK + 'horizons.npz')
top = hz['BaseOlig_m100'][:NTR].astype(np.float64)
bot = hz['Bluemarker_p100'][:NTR].astype(np.float64)
tend = T0 + (NZ-1)*DT
valid = (top>0) & (bot>top) & (top>=T0-1e-6) & (top<=tend+1e-6)
print('valid horizons:', valid.sum(), '/', NTR, ' t0=%.3f tend=%.3f'%(T0,tend))

# 确定性伪随机扰动(ln域), 带一点层位同相结构
rng = np.random.default_rng(20261219)
tgrid = T0 + np.arange(NZ)*DT
pert = np.zeros((NP, NTR, NZ), dtype=np.float32)
for p in range(NP):
    for i in range(NTR):
        tau = np.clip((tgrid-top[i])/(bot[i]-top[i]+1e-9),0,1)
        coh = 0.03*np.sin(2*np.pi*tau)*(1.0-0.2*p)
        pert[p,i] = (coh + 0.01*rng.standard_normal(NZ)).astype(np.float32)

# 写输入
with open(FIN,'wb') as f:
    f.write(struct.pack('<iii',NTR,NZ,NP))
    f.write(struct.pack('<ddd',T0,DT,ALPHA))
    f.write(struct.pack('<i',NTAU))
    f.write(top.astype('<f8').tobytes())
    f.write(bot.astype('<f8').tobytes())
    f.write(pert.astype('<f4').tobytes())
print('wrote',FIN)

# ---- Python 对齐(逐字对应 C++ alignToHorizon 逻辑) ----
def lerp(x,y,q):
    return np.interp(q, x, y)  # np.interp 钳制端点, 与 C++ lerpAt 一致

tau_nodes = np.linspace(0,1,NTAU)
py = pert.copy()
for p in range(NP):
    curve = np.zeros((NTR,NTAU))
    for i in range(NTR):
        if not valid[i]: continue
        tt = top[i] + tau_nodes*(bot[i]-top[i])
        curve[i] = np.interp(tt, tgrid, pert[p,i])
    avg = curve[valid].mean(axis=0)
    for i in range(NTR):
        if not valid[i]: continue
        tau_i = np.clip((tgrid-top[i])/(bot[i]-top[i]),0,1)
        aligned = np.interp(tau_i, tau_nodes, avg)
        py[p,i] = (1-ALPHA)*pert[p,i] + ALPHA*aligned

# ---- 调 C++ ----
r = subprocess.run([CPP,FIN,FOUT],capture_output=True,text=True)
print('CPP stdout:',r.stdout.strip())
if r.returncode!=0:
    print('CPP FAILED:',r.stderr); sys.exit(1)

cpp = np.fromfile(FOUT,dtype='<f4').reshape(NP,NTR,NZ)

# ---- 对比 ----
for p,name in enumerate(['Zp','Zs','Rho']):
    a=py[p][valid].ravel(); b=cpp[p][valid].ravel()
    mad=np.max(np.abs(a-b)); madmean=np.mean(np.abs(a-b))
    c=np.corrcoef(a,b)[0,1]
    denom=np.sqrt(np.mean(a*a))
    print('%s: max_abs=%.3e mean_abs=%.3e rel=%.3e corr=%.8f %s'%(
        name,mad,madmean,mad/denom,c,'PASS' if mad<1e-4 else 'FAIL'))
