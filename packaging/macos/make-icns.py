#!/usr/bin/env python3
# packaging/macos/make-icns.py <in.svg> <out.icns>: a macOS icon (PNG entries
# ic07–ic10 and their @2x variants) from an SVG, rasterised with rsvg-convert.
import struct, subprocess, sys

svg, out = sys.argv[1], sys.argv[2]
# (type, pixel size): 128, 256, 512, 1024 and the retina 16/32/128/256/512 slots.
entries = [(b"ic07", 128), (b"ic08", 256), (b"ic09", 512), (b"ic10", 1024),
           (b"ic11", 32), (b"ic12", 64), (b"ic13", 256), (b"ic14", 512)]
chunks = b""
for kind, px in entries:
    png = subprocess.run(["rsvg-convert", "-w", str(px), "-h", str(px), svg],
                         check=True, capture_output=True).stdout
    chunks += kind + struct.pack(">I", len(png) + 8) + png
with open(out, "wb") as f:
    f.write(b"icns" + struct.pack(">I", len(chunks) + 8) + chunks)
