#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
GeoDevKit - Mine GPR (*.dat) reader / SEG-Y converter.

Data format (reverse engineered from the customer's read_radar.py and
verified across all 75 files under E:\\矿大项目\\雷达数据):

  * 240-byte header = 120 x int16, little endian.
      head[0]  = 26233          magic
      head[2]  = time window    (ns) : 200 / 800 / 1000 / 1100 / 1600
      head[4]  = ntraces + 1    (0 in two damaged files -> infer from file size)
      head[6]  = nsamples/trace       : 1024 / 2048
      head[30] = 1, head[32] = 1, head[34] = 6/20/30 (instrument group),
      head[36] = 522
  * Payload = int16 little endian, row-major (ntraces, nsamples),
    i.e. one trace per row -- exactly what read_radar.py does with
    data.reshape((head[4]-1, head[6])).
  * Some files have trailing garbage (F8/data4.dat, +8072 samples);
    only ntraces*nsamples values are used.

SEG-Y output (rev 1, IEEE float32, big endian) is written in DEPTH domain
by default: SEG-Y stores the sample interval as an integer number of
microseconds (time) or millimetres (depth). GPR intervals are ~0.2-0.8 ns,
which cannot be represented in microseconds, but the two-way travel time
converted to depth with a radar velocity (default 0.1 m/ns) gives a clean
integer millimetre step. OpendTect's SEGY::BinHeader::sampleRate(isdepth)
uses hdt*0.001 m in depth mode, so the Z axis is exact in metres.

Usage:
  python radar_dat.py scan    --root DIR [--json out.json]
  python radar_dat.py preview --file F.dat --out F.png [--gain]
  python radar_dat.py convert --root DIR --out DIR [--dx 0.1]
                              [--velocity 0.1] [--zmode depth|time]
                              [--x0 0 --y0 0 --azimuth 0] [--limit N]

No third-party modules required (stdlib only).
"""

import argparse
import array
import glob
import json
import math
import os
import struct
import sys
import zlib

try:
    sys.stdout.reconfigure(encoding="utf-8")
except Exception:
    pass

MAGIC = 26233
HDR_SIZE = 240
HDR_NINT = HDR_SIZE // 2
TXT_SIZE = 3200
BIN_SIZE = 400
TRCHDR_SIZE = 240


class RadarError(Exception):
    pass


def _pct(vals, q):
    """Cheap quantile from a subsample (avoids sorting millions of ints)."""
    step = max(1, len(vals) // 200000)
    s = sorted(vals[::step])
    if not s:
        return 0.0
    return float(s[min(len(s) - 1, int(q * (len(s) - 1)))])


class RadarDAT(object):
    """A single mine-GPR B-scan."""

    def __init__(self, path):
        self.path = path
        self.size = os.path.getsize(path)
        with open(path, "rb") as f:
            h = f.read(HDR_SIZE)
        if len(h) < HDR_SIZE:
            raise RadarError("header too short: %s" % path)
        self.head = struct.unpack("<%dh" % HDR_NINT, h)
        if self.head[0] != MAGIC:
            raise RadarError("bad magic %d (expect %d): %s"
                             % (self.head[0], MAGIC, path))
        self.ns = int(self.head[6])
        self.timewindow_ns = int(self.head[2])
        if self.ns <= 0 or self.timewindow_ns <= 0:
            raise RadarError("invalid ns/timewindow: %s" % path)
        self.avail = (self.size - HDR_SIZE) // 2
        ntr_hdr = int(self.head[4]) - 1
        # Two files have head[4]==0. The file size still carries the truth:
        # ntr = floor(available int16 / ns).
        self.hdr_traces_valid = ntr_hdr > 0
        if self.hdr_traces_valid:
            self.ntr = min(ntr_hdr, self.avail // self.ns)
            self.trailing = self.avail - self.ntr * self.ns
        else:
            self.ntr = self.avail // self.ns
            self.trailing = self.avail - self.ntr * self.ns
        if self.ntr < 1:
            raise RadarError("no complete trace: %s" % path)
        self.dt_ns = self.timewindow_ns / float(self.ns)
        self.inst_group = int(self.head[34])
        self.data = None

    def load(self):
        need = self.ntr * self.ns * 2
        with open(self.path, "rb") as f:
            f.seek(HDR_SIZE)
            raw = f.read(need)
        if len(raw) < need:
            raise RadarError("truncated payload: %s" % self.path)
        self.data = struct.unpack("<%dh" % (self.ntr * self.ns), raw)
        return self.data

    def depth_step(self, velocity=0.1):
        """Two-way travel time -> depth step in metres."""
        return velocity * self.dt_ns / 2.0

    def info(self, velocity=0.1):
        return {
            "path": self.path,
            "size": self.size,
            "magic": self.head[0],
            "timewindow_ns": self.timewindow_ns,
            "ns": self.ns,
            "ntr": self.ntr,
            "dt_ns": round(self.dt_ns, 9),
            "depth_step_m": round(self.depth_step(velocity), 6),
            "header_ntr": int(self.head[4]) - 1,
            "header_traces_valid": self.hdr_traces_valid,
            "trailing_samples": self.trailing,
            "instrument_group": self.inst_group,
            "head36": int(self.head[36]),
        }

    def amplitude_range(self):
        if self.data is None:
            self.load()
        return min(self.data), max(self.data)

    # ------------------------------------------------------------------
    # PNG preview (pure stdlib). X = trace index, Y = sample index.
    # ------------------------------------------------------------------
    def preview_png(self, outfn, gain=True, maxwidth=None):
        if self.data is None:
            self.load()
        w, h = self.ntr, self.ns
        lo = _pct(self.data, 0.02) if gain else min(self.data)
        hi = _pct(self.data, 0.98) if gain else max(self.data)
        if hi <= lo:
            hi = lo + 1.0
        scale = 255.0 / (hi - lo)
        buf = bytearray(w * h)
        for t in range(w):
            base = t * self.ns
            col = t
            for s in range(h):
                v = (self.data[base + s] - lo) * scale
                buf[s * w + col] = 0 if v < 0 else (255 if v > 255 else int(v))
        write_png_gray(outfn, w, h, buf)

    # ------------------------------------------------------------------
    # SEG-Y writer
    # ------------------------------------------------------------------
    def to_segy(self, outfn, dx=0.1, x0=0.0, y0=0.0, azimuth=0.0,
                velocity=0.1, zmode="depth", line_no=1, line_name=""):
        if self.data is None:
            self.load()
        if zmode not in ("depth", "time"):
            raise RadarError("zmode must be depth or time")

        dz = self.depth_step(velocity)
        if zmode == "depth":
            hdt = max(1, int(round(dz * 1000.0)))      # millimetres
            zstep_m = hdt / 1000.0
            zinfo = ("DEPTH domain, dz=%.6f m/sample (hdt=%d mm), "
                     "v=%.4f m/ns" % (zstep_m, hdt, velocity))
        else:
            hdt = 1                                     # microseconds
            zinfo = ("PSEUDO-TIME domain, 1 us/sample; real dt=%.6f ns, "
                     "time scale x%.1f" % (self.dt_ns, 1000.0 / self.dt_ns))

        txt = self._text_header(line_name, zmode, dx, x0, y0, azimuth,
                                velocity, hdt, zinfo)
        binhdr = self._binary_header(hdt, zmode, line_no)

        ang = math.radians(azimuth)
        ca, sa = math.cos(ang), math.sin(ang)
        outdir = os.path.dirname(os.path.abspath(outfn))
        if outdir and not os.path.isdir(outdir):
            os.makedirs(outdir)

        with open(outfn, "wb") as f:
            f.write(txt)
            f.write(binhdr)
            for t in range(self.ntr):
                x = x0 + t * dx * ca
                y = y0 + t * dx * sa
                f.write(self._trace_header(t, line_no, x, y, hdt))
                a = array.array("f", self.data[t * self.ns:(t + 1) * self.ns])
                if sys.byteorder == "little":
                    a.byteswap()
                f.write(a.tobytes())
        return {
            "segy": outfn,
            "ntr": self.ntr,
            "ns": self.ns,
            "hdt": hdt,
            "zmode": zmode,
            "zinfo": zinfo,
            "dx": dx,
            "x0": x0, "y0": y0, "azimuth": azimuth,
            "velocity": velocity,
            "line_no": line_no,
            "line_name": line_name,
            "size": os.path.getsize(outfn),
        }

    def _text_header(self, line_name, zmode, dx, x0, y0, azimuth,
                     velocity, hdt, zinfo):
        lines = [
            "C 1 GEODEVKIT MINE-GPR SEG-Y  REV 1  IEEE FLOAT32",
            "C 2 SOURCE   : %s" % os.path.basename(self.path)[:60],
            "C 3 LINE     : %s" % line_name[:60],
            "C 4 ORIGINAL : 240-byte header + int16 LE, 1 trace/row",
            "C 5 TRACES   : %d    SAMPLES/TRACE : %d" % (self.ntr, self.ns),
            "C 6 TIME WINDOW : %d ns   DT : %.6f ns" %
                (self.timewindow_ns, self.dt_ns),
            "C 7 %s" % zinfo[:76],
            "C 8 ZMODE    : %s    SEG-Y HDT : %d" % (zmode, hdt),
            "C 9 TRACE SPACING : %.4f m   START : (%.2f, %.2f) m   AZ : %.2f deg"
                % (dx, x0, y0, azimuth),
            "C10 RADAR VELOCITY : %.4f m/ns (two-way depth = v*t/2)" % velocity,
            "C11 COORD SCALER : -100 (stored coords are centimetres), units=m",
            "C12 HEADER GROUP : %d   head[36]=%d   trailing samples=%d" %
                (self.inst_group, int(self.head[36]), self.trailing),
            "C13 NOTE     : Z is depth in metres; import in OpendTect with",
            "C14            Z domain = DEPTH. For a time-domain survey use",
            "C15            --zmode time (pseudo-time, see C7 for scale).",
            "C16 GENERATED BY : uiGeoDevKit/tools/radar_dat.py",
        ]
        while len(lines) < 40:
            lines.append("C%2d" % (len(lines) + 1))
        out = bytearray()
        for i, ln in enumerate(lines[:40]):
            s = ("C%2d %s" % (i + 1, ln[3:]))[:80].ljust(80)
            out += s.encode("ascii", "replace")
        return bytes(out[:TXT_SIZE])

    def _binary_header(self, hdt, zmode, line_no):
        b = bytearray(BIN_SIZE)
        struct.pack_into(">i", b, 0, 1)        # 1-4   job id
        struct.pack_into(">i", b, 4, line_no)  # 5-8   line number
        struct.pack_into(">i", b, 8, 1)        # 9-12  reel number
        struct.pack_into(">h", b, 12, 1)       # 13-14 ntr/record
        struct.pack_into(">h", b, 14, 0)       # 15-16 aux
        struct.pack_into(">H", b, 16, hdt)     # 17-18 sample interval
        struct.pack_into(">H", b, 18, hdt)     # 19-20 original
        struct.pack_into(">H", b, 20, self.ns) # 21-22 ns
        struct.pack_into(">H", b, 22, self.ns) # 23-24 original ns
        struct.pack_into(">h", b, 24, 5)       # 25-26 format 5=IEEE float
        struct.pack_into(">h", b, 26, 1)       # 27-28 fold
        struct.pack_into(">h", b, 28, 4)       # 29-30 sorting (2D profile)
        struct.pack_into(">h", b, 30, 1)       # 31-32 vertical sum
        struct.pack_into(">h", b, 54, 1)       # 55-56 measurement system 1=m
        struct.pack_into(">h", b, 300, 0x0100) # 301-302 rev 1.0
        struct.pack_into(">h", b, 302, 1)      # 303-304 fixed length
        struct.pack_into(">h", b, 304, 0)      # 305-306 no ext headers
        return bytes(b)

    def _trace_header(self, t, line_no, x, y, hdt):
        b = bytearray(TRCHDR_SIZE)
        n = t + 1
        struct.pack_into(">i", b, 0, n)        # 1-4   tracl
        struct.pack_into(">i", b, 4, n)        # 5-8   tracr
        struct.pack_into(">i", b, 8, line_no)  # 9-12  fldr
        struct.pack_into(">i", b, 12, n)       # 13-16 tracf
        struct.pack_into(">i", b, 16, n)       # 17-20 ep / shotpoint
        struct.pack_into(">i", b, 20, n)       # 21-24 cdp
        struct.pack_into(">i", b, 24, 1)       # 25-28 cdpt
        struct.pack_into(">h", b, 28, 1)       # 29-30 trid (seismic)
        struct.pack_into(">h", b, 30, 1)       # 31-32 nvs
        struct.pack_into(">h", b, 32, 1)       # 33-34 nhs
        struct.pack_into(">h", b, 34, 1)       # 35-36 duse
        struct.pack_into(">h", b, 70, -100)    # 71-72 scalco = divide by 100
        cx, cy = int(round(x * 100)), int(round(y * 100))
        struct.pack_into(">i", b, 72, cx)      # 73-76 sx
        struct.pack_into(">i", b, 76, cy)      # 77-80 sy
        struct.pack_into(">i", b, 80, cx)      # 81-84 gx
        struct.pack_into(">i", b, 84, cy)      # 85-88 gy
        struct.pack_into(">h", b, 88, 1)       # 89-90 counit = metres
        struct.pack_into(">h", b, 108, 0)      # 109-110 delrt
        struct.pack_into(">H", b, 114, self.ns) # 115-116 ns
        struct.pack_into(">H", b, 116, hdt)    # 117-118 dt
        struct.pack_into(">i", b, 180, cx)     # 181-184 Xcdp
        struct.pack_into(">i", b, 184, cy)     # 185-188 Ycdp
        struct.pack_into(">i", b, 188, line_no) # 189-192 inline = line no
        struct.pack_into(">i", b, 192, n)      # 193-196 crossline = trace
        struct.pack_into(">i", b, 196, n)      # 197-200 shotpoint
        return bytes(b)


def write_png_gray(path, w, h, buf):
    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff))

    raw = b"".join(b"\x00" + bytes(buf[y * w:(y + 1) * w]) for y in range(h))
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 6)) +
           chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(png)


def scan(root, velocity=0.1, do_json=None):
    files = sorted(glob.glob(os.path.join(root, "**", "*.dat"), recursive=True))
    rows, errs = [], []
    for fp in files:
        try:
            r = RadarDAT(fp)
            d = r.info(velocity)
            d["relpath"] = os.path.relpath(fp, root).replace("\\", "/")
            rows.append(d)
        except Exception as e:
            errs.append({"path": fp, "error": str(e)})
    print("scanned %d .dat files under %s" % (len(files), root))
    print("  valid: %d   errors: %d" % (len(rows), len(errs)))
    print("  traces total: %d   samples total: %d" %
          (sum(r["ntr"] for r in rows),
           sum(r["ntr"] * r["ns"] for r in rows)))
    for k in ("timewindow_ns", "ns", "instrument_group"):
        vals = {}
        for r in rows:
            vals[r[k]] = vals.get(r[k], 0) + 1
        print("  %-18s %s" % (k, dict(sorted(vals.items()))))
    damaged = [r["relpath"] for r in rows if not r["header_traces_valid"]]
    tails = [(r["relpath"], r["trailing_samples"]) for r in rows
             if r["trailing_samples"] > 0]
    print("  damaged head[4]=0 : %s" % damaged)
    print("  trailing garbage  : %s" % tails)
    if do_json:
        with open(do_json, "w", encoding="utf-8") as f:
            json.dump({"root": root, "files": rows, "errors": errs},
                      f, ensure_ascii=False, indent=2)
        print("  report -> %s" % do_json)
    return rows


def _safe_name(relpath):
    s = relpath.replace("\\", "__").replace("/", "__")
    for ch in ' :*?"<>|':
        s = s.replace(ch, "_")
    return s[:-4] if s.lower().endswith(".dat") else s


def convert(root, out, velocity=0.1, dx=0.1, x0=0.0, y0=0.0,
            azimuth=0.0, zmode="depth", limit=0, one=None):
    files = ([one] if one else
             sorted(glob.glob(os.path.join(root, "**", "*.dat"),
                              recursive=True)))
    if limit:
        files = files[:limit]
    manifest = []
    for i, fp in enumerate(files, 1):
        try:
            r = RadarDAT(fp)
            rel = os.path.relpath(fp, root).replace("\\", "/")
            name = _safe_name(rel)
            outfn = os.path.join(out, name + ".sgy")
            m = r.to_segy(outfn, dx=dx, x0=x0, y0=y0, azimuth=azimuth,
                          velocity=velocity, zmode=zmode,
                          line_no=i, line_name=name)
            m["source"] = rel
            manifest.append(m)
            print("[%2d/%d] %-52s %4d x %4d -> %s" %
                  (i, len(files), rel[:52], r.ntr, r.ns,
                   os.path.basename(outfn)))
        except Exception as e:
            print("[%2d/%d] FAILED %s : %s" % (i, len(files), fp, e))
            manifest.append({"source": fp, "error": str(e)})
    with open(os.path.join(out, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump({"root": root, "zmode": zmode, "dx": dx,
                   "velocity": velocity, "x0": x0, "y0": y0,
                   "azimuth": azimuth, "files": manifest},
                  f, ensure_ascii=False, indent=2)
    print("done: %d files -> %s (manifest.json written)" % (len(manifest), out))
    return manifest


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")

    s = sub.add_parser("scan", help="scan a directory and report the format")
    s.add_argument("--root", required=True)
    s.add_argument("--json", default="")
    s.add_argument("--velocity", type=float, default=0.1)

    p = sub.add_parser("preview", help="render one B-scan to PNG")
    p.add_argument("--file", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--gain", action="store_true")

    c = sub.add_parser("convert", help="convert .dat to SEG-Y")
    c.add_argument("--root", required=True)
    c.add_argument("--out", required=True)
    c.add_argument("--file", default="", help="convert only this file")
    c.add_argument("--dx", type=float, default=0.1)
    c.add_argument("--x0", type=float, default=0.0)
    c.add_argument("--y0", type=float, default=0.0)
    c.add_argument("--azimuth", type=float, default=0.0)
    c.add_argument("--velocity", type=float, default=0.1)
    c.add_argument("--zmode", choices=["depth", "time"], default="depth")
    c.add_argument("--limit", type=int, default=0)

    a = ap.parse_args()
    if a.cmd == "scan":
        scan(a.root, a.velocity, a.json or None)
    elif a.cmd == "preview":
        r = RadarDAT(a.file)
        r.preview_png(a.out, a.gain)
        print("%s: %d traces x %d samples -> %s" % (a.file, r.ntr, r.ns, a.out))
    elif a.cmd == "convert":
        convert(a.root, a.out, a.velocity, a.dx, a.x0, a.y0,
                a.azimuth, a.zmode, a.limit, a.file or None)
    else:
        ap.print_help()


if __name__ == "__main__":
    main()
