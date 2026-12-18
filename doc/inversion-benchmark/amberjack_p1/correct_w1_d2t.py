# -*- coding: utf-8 -*-
"""P1c: correct W1 sonic-integration D2T toward Jason checkshot anchors.
Our sonic D2T drifts ~60-90ms too LARGE in deeper section (events too LATE),
confirmed by sliding-window xcorr: syn needs -90ms shift to match seismic.
Jason anchors (TimeAlignedWells/OCS-G_05825_1.wll history):
  5322.32 ft -> 1802 ms ; 5588 ft -> 1868 ms
Our sonic: 1861.2 / 1933.6 ms => subtract 59 / 66 ms.
Knots store DELTA_TO_SUBTRACT (ms, positive); shallow unchanged.
"""
import h5py, numpy as np, shutil
from pathlib import Path

P = Path(r'E:\OpendTectData\Amberjack_Jason\WellInfo\W1.h5')
BAK = Path(r'E:\OpendTectData\Amberjack_Jason\WellInfo\W1.h5.bak_sonic')
if not BAK.exists():
    shutil.copy(P,BAK); print('backup ->',BAK)

# (depth_ft, ms to SUBTRACT from our TWT)
knots = [(0.0,0.0),(4400.0,0.0),(4750.0,15.0),(5110.0,40.0),
         (5322.32,59.2),(5588.0,65.6),(6500.0,90.0),(7640.0,118.0),
         (9332.0,160.0),(11000.0,190.0)]
def sub_at(md):
    return np.interp(md,[k[0] for k in knots],[k[1] for k in knots])

# 每次都从原始备份重载，保证可重复
shutil.copy(BAK,P)
with h5py.File(P,'r') as f:
    md=f['Time-Depth Models/0/MDs'][:]
    twt=f['Time-Depth Models/0/TWTs'][:].copy()

sub=sub_at(md)
twt2=twt - sub/1000.0
twt2=np.maximum.accumulate(twt2)

print('depth(ft)  before(s)  after(s)  subtract(ms)')
for d in [4422,4757,5110,5322.32,5588,5830,6567,7640,9332]:
    k=np.argmin(np.abs(md-d))
    print(' %8.0f   %8.4f  %8.4f   %+7.1f'%(md[k],twt[k],twt2[k],sub[k]))
print('anchor check: 5322ft -> %.1fms (Jason 1802), 5588ft -> %.1fms (Jason 1868)'%(
    twt2[np.argmin(np.abs(md-5322.32))]*1000, twt2[np.argmin(np.abs(md-5588))]*1000))

with h5py.File(P,'a') as f:
    f['Time-Depth Models/0/TWTs'][:]=twt2
print('W1.h5 D2T corrected (deep TWT reduced toward Jason).')
