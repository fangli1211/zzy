"""
探查 5 口 Jason TimeAlignedWells .wll 文件：
1) 自动定位 AI 曲线数组（big-endian f4，值域 ~3e6..6e6 的最长连续段）
2) 打印候选段的长度/均值/起止 float idx，用于盲井时间域 AI 提取
"""
import numpy as np
from pathlib import Path

BASE = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
            r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')


def longest_runs(mask):
    """返回 mask 中连续 True 段的 (start, length)，按长度降序"""
    d = np.diff(np.concatenate(([0], mask.astype(np.int8), [0])))
    starts = np.where(d == 1)[0]
    ends = np.where(d == -1)[0]
    runs = sorted(zip(starts, ends - starts), key=lambda x: -x[1])
    return runs


for wll in sorted(BASE.glob('*.wll')):
    raw = wll.read_bytes()
    fl = np.frombuffer(raw, dtype='>f4', count=len(raw) // 4).astype(np.float64)
    # AI 阻抗量级 ~4.8e6；用宽松窗口 2e6..8e6 抓连续段
    mask = (fl > 2e6) & (fl < 8e6)
    runs = longest_runs(mask)
    print('=' * 70)
    print(wll.name, ' size=%.2fMB' % (len(raw) / 1e6), ' floats=%d' % len(fl))
    print('  top AI-like runs (idx, len, mean, min, max):')
    shown = 0
    for s, n in runs:
        if n < 500:
            break
        seg = fl[s:s + n]
        print('    idx=%-9d len=%-6d mean=%.4g  [%.4g..%.4g]' %
              (s, n, seg.mean(), seg.min(), seg.max()))
        shown += 1
        if shown >= 8:
            break
