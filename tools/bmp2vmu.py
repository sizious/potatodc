#!/usr/bin/env python3
"""bmp2vmu.py IN.bmp OUT.BIN

Converts a 48x32 BMP into a VMU screen picture: 192 bytes, 6 per row from
the top, the leftmost pixel in the high bit of each byte (the VMU LCD
layout). Dark pixels (brightness under 50%) are the pixels that are on.

Takes uncompressed BMPs of 1, 4, 8, 24 or 32 bits per pixel (what Paint and
most editors save). Used by stage_theme.sh for a theme's VMUICON.bmp.
"""
import struct
import sys

W, H = 48, 32


def fail(msg):
    sys.exit("bmp2vmu: %s: %s" % (sys.argv[1], msg))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data = open(sys.argv[1], "rb").read()
    if data[:2] != b"BM" or len(data) < 54:
        fail("not a BMP file")
    offset = struct.unpack_from("<I", data, 10)[0]
    hsize, w, h, planes, bpp, comp = struct.unpack_from("<IiiHHI", data, 14)
    top_down = h < 0
    h = abs(h)
    if (w, h) != (W, H):
        fail("%dx%d, a VMU screen is %dx%d" % (w, h, W, H))
    if comp not in (0, 3) or bpp not in (1, 4, 8, 24, 32) or (comp == 3 and bpp != 32):
        fail("%d bits per pixel, compression %d: save it uncompressed "
             "(1, 4, 8, 24 or 32 bits)" % (bpp, comp))

    palette = []
    if bpp <= 8:
        ncol = struct.unpack_from("<I", data, 46)[0] or (1 << bpp)
        base = 14 + hsize
        for i in range(ncol):
            b, g, r = data[base + 4 * i:base + 4 * i + 3]
            palette.append((r, g, b))

    stride = ((w * bpp + 31) // 32) * 4
    out = bytearray(W * H // 8)
    for y in range(H):
        row = offset + (y if top_down else H - 1 - y) * stride
        for x in range(W):
            if bpp <= 8:
                bit = x * bpp
                byte = data[row + bit // 8]
                idx = (byte >> (8 - bpp - bit % 8)) & ((1 << bpp) - 1)
                r, g, b = palette[idx]
            else:
                p = row + x * (bpp // 8)
                b, g, r = data[p:p + 3]
            if r * 299 + g * 587 + b * 114 < 128 * 1000:     # dark: on
                out[y * 6 + x // 8] |= 0x80 >> (x % 8)
    open(sys.argv[2], "wb").write(out)
    print("%s: %dx%d, %d pixels on" % (sys.argv[2], W, H, sum(bin(v).count("1") for v in out)))


main()
