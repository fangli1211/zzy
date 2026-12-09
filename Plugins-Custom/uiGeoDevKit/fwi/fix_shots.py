# -*- coding: utf-8 -*-
"""
Normalize the inline shots cube from sfmodeling2d into a standard RSF pair.

Invoked by SCons as:

    Flow('shots', 'shotsraw', 'python3 ./fix_shots.py')

and from Windows as:

    GEODEVKIT_MAD_WORKDIR=<dir> python fix_shots.py < shotsraw > shots.rsf

The raw "header + inline binary" arrives on stdin; this script writes the
normalized text header to stdout and the binary payload to shots.rsf@.

All paths are relative to the current working directory (SCons runs from the
Madagascar work dir), so the flow is portable across machines.  The optional
GEODEVKIT_MAD_WORKDIR environment variable only selects where the sidecar is
written when the script is called outside SCons.
"""
import os
import sys
from pathlib import Path

# nt, ng, ns -- override via env if the acquisition geometry changes.
N1 = int(os.environ.get('GEODEVKIT_MAD_NT', '650'))
N2 = int(os.environ.get('GEODEVKIT_MAD_NG', '80'))
N3 = int(os.environ.get('GEODEVKIT_MAD_NS', '3'))
NBYTES = N1 * N2 * N3 * 4

workdir = Path(os.environ.get('GEODEVKIT_MAD_WORKDIR', '.')).resolve()

raw = sys.stdin.buffer.read()
# sfmodeling2d copies the input model's header first, then writes its own
# parameter block, so there are multiple blank lines. The binary payload is
# always the last NBYTES bytes; slicing from the first blank line would leave
# text in the data and blow the amplitudes up to ~1e35.
if len(raw) < NBYTES:
    raise SystemExit('unexpected inline size: %d (need %d)' % (len(raw), NBYTES))
data = raw[-NBYTES:]

(workdir / 'shots.rsf@').write_bytes(data)
header = (
    'n1=%d n2=%d n3=%d d1=0.0015 d2=10 d3=10 o1=0 o2=0 o3=0\n'
    'in="shots.rsf@"\n'
    'data_format="native_float"\n'
    'esize=4\n'
    'label1="Time" unit1="s" label2="Lateral" unit2="m" '
    'label3="Shot"\n'
    'amp=1 fm=5\n'
    # sffwi2d reads the acquisition geometry from the shots header.
    'sxbeg=10 szbeg=14 jsx=35 jsz=0\n'
    'gxbeg=2 gzbeg=14 jgx=1 jgz=0 csdgather=0\n'
) % (N1, N2, N3)
sys.stdout.write(header)
sys.stderr.write('shots normalized: header %d bytes, data %d bytes\n'
                 % (len(header), len(data)))
