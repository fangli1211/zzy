# -*- coding: utf-8 -*-
"""
独立盲井 QC：
- 反演体 inv_ai.f32 来自 P2（只用 W1 井做井控/低频）。
- W2..W5 从未参与反演 —— 用它们 Jason TimeAlignedWells 的时间域 AI 真值
  抽取反演体对应井道做相关/RMSE，得到诚实的独立精度基线。
- W1 用于校准 f32 的存储布局（已知 inv_well_corr≈0.7897）。
"""
import numpy as np
from pathlib import Path

ROOT = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
INV = ROOT / 'inversion_compare' / 'amberjack_W1_P2timeai' / 'inv_ai.f32'

NINL, NCRL, NZ = 166, 265, 1001
IL0, CR0 = 2171, 6005
T0, DT = 0.5, 0.002          # s
FT2M = 3.28084
OUT_DT = 2.0                 # ms (时间域 AI 重采样步长)

# 井：编号 -> (snap inline, xline, AI idx, n, 真实时间网格 idx)
WELLS = {
    '1': (2244, 6187, 964157, 8339, 972498),   # W1 注入井（校准用）
    '2': (2216, 6156, 1082037, 8330, 1090369),
    '3': (2261, 6101, 144139, 6527, 150668),
    '4': (2280, 6190, 132803, 6241, 139046),
    '5': (2266, 6147, 132242, 6685, 138929),
}

vol = np.fromfile(str(INV), dtype='<f4')
print('inv floats', vol.size, 'expect', NINL * NCRL * NZ)
vol = vol.reshape((NINL, NCRL, NZ))   # 假设 A: [il][cr][z]

# 每口井的时间域 AI 真值（从 .wll 直接提取，同 extract 脚本逻辑）
def well_truth(num, idx, count, tgidx):
    raw = (WLLDIR / ('OCS-G_05825_%s.wll' % num)).read_bytes()
    fl = np.frombuffer(raw, dtype='>f4', count=len(raw) // 4)
    ai = fl[idx:idx + count].astype(np.float64) * FT2M   # -> SI scale
    tfine = fl[tgidx:tgidx + count].astype(np.float64)    # 真实 TWT ms 网格
    twt = np.arange(tfine[0], tfine[-1], OUT_DT)
    ai2 = np.interp(twt, tfine, ai)
    return twt, ai2

def trace(il, cr, layout='A'):
    i, c = il - IL0, cr - CR0
    if layout == 'A':   return vol[i, c, :]
    if layout == 'B':   return np.fromfile(str(INV), dtype='<f4').reshape((NCRL, NINL, NZ))[c, i, :]
    if layout == 'C':   return np.fromfile(str(INV), dtype='<f4').reshape((NZ, NINL, NCRL))[:, i, c]

def compare(pred, twt_ms, ai, verbose=False, shift_search=False):
    # 反演体时间轴 ms
    zt_ms = (T0 + np.arange(NZ) * DT) * 1000.0
    best = None
    shifts = np.arange(-250, 250.1, 2) if shift_search else [0]
    for sh in shifts:
        ai_interp = np.interp(twt_ms + sh, zt_ms, pred)
        ok = np.isfinite(ai) & np.isfinite(ai_interp) & (ai > 0)
        x, y = ai[ok], ai_interp[ok]
        if len(x) < 20: continue
        corr = np.corrcoef(x, y)[0, 1]
        rmse = np.sqrt(np.mean((y - x) ** 2)) / x.mean() * 100
        if best is None or corr > best[0]:
            best = (corr, rmse, len(x), sh)
    if verbose:
        print('    n=%d corr=%.4f rmse=%.2f%% shift=%.0fms  pred_mean=%.4g truth_mean=%.4g' %
              (best[2], best[0], best[1], best[3],
               np.interp(twt_ms + best[3], zt_ms, pred)[np.isfinite(ai)].mean(), ai[np.isfinite(ai)].mean()))
    return best

print('\n=== 布局校准（用 W1，目标 inv_well_corr≈0.7897）===')
twt1, ai1 = well_truth('1', 964157, 8339, 972498)
for lay in 'ABC':
    tr = trace(2244, 6187, lay)
    print(' layout %s:' % lay, end='')
    r = compare(tr, twt1, ai1, verbose=True)

print('\n=== 独立盲井 QC（layout A）===')
print('  两套口径：A=零时移(反演体真实输出)；B=±250ms 时移搜索(理想井震标定上界)')
rows = []
for num in ['1', '2', '3', '4', '5']:
    il, cr, idx, n, tgidx = WELLS[num]
    twt, ai = well_truth(num, idx, n, tgidx)
    tr = trace(il, cr, 'A')
    r0 = compare(tr, twt, ai, shift_search=False)   # 零时移
    rb = compare(tr, twt, ai, shift_search=True)    # 带时移
    tag = '注入井' if num == '1' else '盲井'
    if r0 and rb:
        rows.append((num, tag, r0[0], r0[1], rb[0], rb[1], rb[3]))
        print('  W%s %-4s 零时移 corr=%.4f rmse=%.2f%% | 最佳时移 corr=%.4f rmse=%.2f%% @%+.0fms' %
              (num, tag, r0[0], r0[1], rb[0], rb[1], rb[3]))

print('\n=== 汇总 ===')
for tag in ['注入井','盲井']:
    grp = [r for r in rows if r[1] == tag]
    if grp:
        print('  %s(n=%d): 零时移 corr均=%.4f rmse均=%.2f%% | 最佳时移 corr均=%.4f rmse均=%.2f%%' %
              (tag, len(grp), np.mean([r[2] for r in grp]), np.mean([r[3] for r in grp]),
               np.mean([r[4] for r in grp]), np.mean([r[5] for r in grp])))
