"""
探查本机其它 Jason 项目是否具备做井震联合标定/严格盲检的数据条件：
1) 各项目 .wll 是否含时间域 AI 真值（值域 2e6..8e6 的连续段）
2) 子波质量（归一化后主瓣/旁瓣/坏点）
3) LAS 是否含井位与声波/密度曲线
候选：North_Sea(6井)、synthetic_wedge_AVO(9井)、Blackfoot(13井)、Alba_ava(5井)、AVO_Analysis(9井)
"""
import numpy as np
from pathlib import Path

BASE = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project')

CANDIDATES = {
    'North_Sea': BASE / '101_training_data/North_Sea/EXTRAS',
    'synthetic_wedge_AVO': BASE / 'synthetic_wedge_AVO/WELLS',
    'Blackfoot': BASE / '201_training_data/Blackfoot',
    'Alba_ava': BASE / '201_training_data/Alba_ava',
    'AVO_Analysis': BASE / '201_training_data/AVO_Analysis/WELLS',
}

def longest_runs(mask, minlen=300):
    d = np.diff(np.concatenate(([0], mask.astype(np.int8), [0])))
    starts = np.where(d == 1)[0]; ends = np.where(d == -1)[0]
    return sorted(zip(starts, ends-starts), key=lambda x: -x[1])

print('='*80)
print('一、各项目 .wll 时间域 AI 真值探测（big-endian f4）')
for name, d in CANDIDATES.items():
    wlls = sorted(d.glob('*.wll')) if d.exists() else []
    print('\n### %s : %d 口井 (dir exists=%s)' % (name, len(wlls), d.exists()))
    if not wlls:
        continue
    for wll in wlls[:4]:  # 每项目最多看4口
        raw = wll.read_bytes()
        fl = np.frombuffer(raw, dtype='>f4', count=len(raw)//4).astype(np.float64)
        # AI-like：2e6..8e6；也打印密度/速度-like 段参考
        for label, lo, hi in [('AI', 2e6, 8e6)]:
            mask = (fl > lo) & (fl < hi)
            runs = longest_runs(mask)
            top = [(s,n,fl[s:s+n].mean()) for s,n in runs if n>=300][:2]
            desc = '  '.join('idx=%d len=%d mean=%.3g' % (s,n,m) for s,n,m in top)
            print('  %-22s floats=%-8d %s' % (wll.name, len(fl), desc or '(no AI-like run)'))

print('\n'+'='*80)
print('二、子波质量对比（归一化后）')
WAVS = {
    'Amberjack': BASE/'101_training_data/Amberjack_Block109/FOR_IMPORT/WAVELETS/ASCII/wavelet.dat',
    'North_Sea': BASE/'101_training_data/North_Sea/FOR_IMPORT/WAVELET/wavelet.dat',
}
def parse_wav(p):
    vals=[]
    for l in p.read_text().splitlines():
        if l.startswith('"*') or not l.strip(): continue
        try: vals.append(float(l.strip().strip('"')))
        except: pass
    return np.array(vals)
for name,p in WAVS.items():
    if not p.exists(): continue
    v=parse_wav(p)
    # 头3个是元数据(起始/间隔/点数)的情况
    if name=='Amberjack' and len(v)>80:
        # 第4行可能是 wavelet"..."none"..."time..."..."ms" 非数字已跳过；前3数字是 -80,2,81
        if abs(v[0])>50 and len(v)>80: v=v[3:]
    if name=='North_Sea':
        # 前3个是 -0.056, 0.004, 29
        if len(v)>30: v=v[3:]
    vn=v/np.max(np.abs(v))
    peak=np.argmax(np.abs(vn))
    print('  %-10s n=%-4d peak@%d  max=%.3f min=%.3f  端点=%.3f/%.3f  末端异常(>3sigma)=%s'
          %(name,len(vn),peak,vn.max(),vn.min(),vn[0],vn[-1], bool(np.any(np.abs(vn[-5:])>3))))
    print('     前8点:', np.round(vn[:8],3))

print('\n'+'='*80)
print('三、LAS 井位/曲线（North_Sea 6井）')
LASD = BASE/'101_training_data/North_Sea/FOR_IMPORT/WELLS'
for las in sorted(LASD.glob('*.las'))[:2]:
    txt=las.read_text(errors='ignore')
    import re
    loc=re.search(r'LOC\.\s+([-\d.]+)\s+([-\d.]+)',txt)
    curves=re.findall(r'^([A-Za-z][A-Za-z0-9_-]*)\s*\.\s*',txt,re.M)
    print('  %s LOC=%s  curves(head)=%s'%(las.name, loc.groups() if loc else '?', list(dict.fromkeys(curves))[:12]))
