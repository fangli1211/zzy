# -*- coding: utf-8 -*-
"""
从 Jason TimeAlignedWells (.wll) 批量提取 5 口井各自的时间域 AI。
输出：amberjack_prepared/<wellname>_ai.txt  (TWT_ms  AI_SI)，
供 OD_GEODEVKIT_INV_AI_TWT_DIR 按井名匹配使用。

修复 P2 的 bug：此前单文件 W1 被套用到所有井，污染了低频模型。
"""
import numpy as np
from pathlib import Path

WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
OUT = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36\amberjack_prepared\time_ai_dir')
OUT.mkdir(parents=True, exist_ok=True)
FT2M = 3.28084
# num -> (AI idx, count, timegrid idx)
WELLS = {'1':(964157,8339,972498), '2':(1082037,8330,1090369),
         '3':(144139,6527,150668), '4':(132803,6241,139046), '5':(132242,6685,138929)}

for num,(idx,n,tg) in WELLS.items():
    wname = 'OCS-G_05825_%s' % num
    raw = (WLLDIR/('OCS-G_05825_%s.wll'%num)).read_bytes()
    fl = np.frombuffer(raw, dtype='>f4', count=len(raw)//4)
    ai = fl[idx:idx+n].astype(np.float64)*FT2M
    tfine = fl[tg:tg+n].astype(np.float64)
    # 抗混叠：重采样到 2ms
    twt = np.arange(tfine[0], tfine[-1], 2.0)
    ai2 = np.interp(twt, tfine, ai)
    out = OUT/('%s_ai.txt'%wname)
    with open(out,'w',encoding='utf-8') as f:
        f.write('# TWT_ms  AI_SI   Jason TimeAlignedWells OCS-G_05825_%s\n'%num)
        for t,a in zip(twt,ai2):
            f.write('%.4f\t%.2f\n'%(t,a))
    print('%s: n=%d TWT %.1f..%.1f AI_mean=%.4g -> %s' %
          (wname, len(twt), twt[0], twt[-1], ai2.mean(), out.name))
print('DIR', OUT)
