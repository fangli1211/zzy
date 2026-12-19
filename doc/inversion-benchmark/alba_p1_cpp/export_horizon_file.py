#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把解码好的 horizons.npz 导出为 C++ 内核可读取的层位文本文件。
格式: inl crl top_sec bot_sec  (四列, 按 (inl,crl) 映射)
top=BaseOlig-100ms, bot=Bluemarker+100ms (与 P1 Python 实验窗口一致)
"""
import numpy as np

OUT = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
hz = np.load(OUT + 'horizons.npz')
inl = hz['inline']; crl = hz['cdp']
top = hz['BaseOlig_m100']; bot = hz['Bluemarker_p100']

path = OUT + 'alba_horizons.txt'
with open(path, 'w', encoding='ascii') as f:
    f.write('# Alba_ava horizons for GeoDevKit P1 layer-align\n')
    f.write('# inl crl top_sec bot_sec (BaseOlig-100ms / Bluemarker+100ms)\n')
    for i in range(len(inl)):
        f.write('%d %d %.6f %.6f\n' % (inl[i], crl[i], top[i], bot[i]))
print('wrote', path, len(inl), 'traces')
print('top range %.4f-%.4f  bot range %.4f-%.4f' % (top.min(), top.max(), bot.min(), bot.max()))
# 同时导出两列版(按道序), 供无(inl,crl)网格的演示用
path2 = OUT + 'alba_horizons_2col.txt'
with open(path2, 'w', encoding='ascii') as f:
    f.write('# top_sec bot_sec (trace order)\n')
    for i in range(len(inl)):
        f.write('%.6f %.6f\n' % (top[i], bot[i]))
print('wrote', path2)
