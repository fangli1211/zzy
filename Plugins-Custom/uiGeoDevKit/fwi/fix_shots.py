# -*- coding: utf-8 -*-
"""
Normalize the inline shots cube from sfmodeling2d into a standard RSF pair.

Invoked by SCons as:

    Flow('shots', 'shotsraw', 'python3 /cygdrive/e/fwi_demo/fix_shots.py')

so the raw "header + inline binary" arrives on stdin and this script must
write the normalized text header to stdout. The binary payload goes to the
sidecar shots.rsf@; the stale header (n1=80 n2=100 in=true.rsf@) copied from
the velocity model is replaced by the correct 650 x 80 x 3 shape.
"""
import sys
from pathlib import Path

D = Path(r'E:\fwi_demo')
CYG = '/cygdrive/e/fwi_demo'
N1, N2, N3 = 650, 80, 3          # nt, ng, ns
NBYTES = N1 * N2 * N3 * 4

raw = sys.stdin.buffer.read()
# sfmodeling2d copies the input model's header first, then writes its own
# parameter block, so there are multiple blank lines.  The binary payload is
# always the last NBYTES bytes; slicing from the first blank line would leave
# text in the data and blow up to ~1e35.
if len(raw) < NBYTES:
    raise SystemExit('unexpected inline size: %d (need %d)' % (len(raw), NBYTES))
data = raw[-NBYTES:]

(D / 'shots.rsf@').write_bytes(data)
header = (
    'n1=%d n2=%d n3=%d d1=0.0015 d2=10 d3=10 o1=0 o2=0 o3=0\n'
    'in="%s/shots.rsf@"\n'
    'data_format="native_float"\n'
    'esize=4\n'
    'label1="Time" unit1="s" label2="Lateral" unit2="m" '
    'label3="Shot"\n'
    'amp=1 fm=5\n'
    # sffwi2d reads the acquisition geometry from the shots header.
    'sxbeg=10 szbeg=14 jsx=35 jsz=0\n'
    'gxbeg=2 gzbeg=14 jgx=1 jgz=0 csdgather=0\n'
) % (N1, N2, N3, CYG)
sys.stdout.write(header)
sys.stderr.write('shots normalized: header %d bytes, data %d bytes\n'
                 % (len(header), len(data)))
