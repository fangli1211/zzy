"""
从 Jason TimeAlignedWells (.wll) 提取 W1 井的时间域阻抗(AI)曲线。

.wll 是 Jason 专有二进制格式：曲线以 big-endian float32 数组存储，
每个数组前后紧跟一个时间网格(float32, dt=0.15234ms)。

经逆向确认 OCS-G_05825_1.wll 内布局：
  - AI 曲线 @byte 3856628 (float idx 964157), n=8339
  - 均值 4.829e6 g/cc*ft/s -> 与 Jason 反演成果 AI 均值 4.826e6 一致
  - 对应时间网格 1065.12..2335.68 ms, dt=0.15234ms
  - 时间域 AI (SI x1000) = AI * 3.28084

用法: python extract_w1_time_ai.py
输出: amberjack_prepared/w1_jason_time_ai.txt  (TWT_ms  AI_SI  AI_jason单位)
"""
import numpy as np

WLL = (r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
       r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells'
       r'\OCS-G_05825_1.wll')
OUT = r'E:\AI\workbuddy\2026-12-16-10-31-36\amberjack_prepared\w1_jason_time_ai.txt'

# Jason AI -> SI (m/s * g/cc): g/cc*ft/s * 3.28084 = g/cc*m/s; x1000 for OpendTect AI style
FT2M = 3.28084

AI_IDX = 964157      # float index of 8339-pt AI curve (mean 4.829e6)
N = 8339
T0 = 1065.12         # ms
DT = 0.15234         # ms

with open(WLL, 'rb') as f:
    raw = f.read()
fl = np.frombuffer(raw, dtype='>f4', count=len(raw)//4)

ai_jason = fl[AI_IDX:AI_IDX+N].astype(float)          # g/cc*ft/s
twt_fine = T0 + np.arange(N) * DT                       # ms, 0.15234ms sampling

# IMPORTANT: the .wll AI is sampled at 0.15234ms, far finer than the inversion
# grid (2ms). Feeding the fine curve directly inflates the reflection series
# (log-derivative std 0.0014 -> 0.0175, 12.8x) and corrupts wavelet extraction
# (spurious 75Hz spike). Anti-alias resample to the 2ms inversion grid first.
OUT_DT = 2.0
twt = np.arange(twt_fine[0], twt_fine[-1], OUT_DT)
ai_jason = np.interp(twt, twt_fine, ai_jason)

# Match the well log's native AI scale (~1.5e7): g/cc*ft/s * 3.28084 -> g/cc*m/s.
# Do NOT multiply by another 1000; openWell applies aiScale itself.
ai_si = ai_jason * FT2M

# sanity checks
assert 4.5e6 < ai_jason.mean() < 5.2e6, ai_jason.mean()
assert ai_jason.min() > 0 and np.isfinite(ai_jason).all()

with open(OUT, 'w', encoding='utf-8') as f:
    f.write('# TWT_ms\tAI(g/cc*m/s scale)\tAI_jason(g/cc*ft/s)\n')
    f.write('# extracted from Jason TimeAlignedWells/OCS-G_05825_1.wll\n')
    for t, ais, aij in zip(twt, ai_si, ai_jason):
        f.write('%.4f\t%.2f\t%.2f\n' % (t, ais, aij))

print('WROTE', OUT)
print('  n=%d  TWT %.2f..%.2f ms  dt=%.2f ms (anti-aliased)' % (len(twt), twt[0], twt[-1], OUT_DT))
print('  AI_jason mean %.0f (%.4g..%.4g)' % (ai_jason.mean(), ai_jason.min(), ai_jason.max()))
print('  AI_SI     mean %.0f' % ai_si.mean())
