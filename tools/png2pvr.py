#!/usr/bin/env python3
"""
png2pvr.py - PNG <-> Sega PVR textures for PotatoDC themes (no PIL needed).

  png2pvr.py bg   in.png  BKGND.PVR   background, RGB565
                                      640x480 -> 1024x512 rectangle, drawn 1:1
                                      square power of two -> twiddled, stretched
  png2pvr.py font in.png  FONT.PVR    font atlas, 512x512, twiddled ARGB4444
  png2pvr.py icon in.png  BTN_A.PVR   icon (buttons, cursor, arrows): square power
                                      of two (32x32), twiddled ARGB4444
  png2pvr.py topng in.PVR out.png     decode a PVR (RGB565/ARGB1555/ARGB4444,
                                      twiddled or rectangle) back to PNG

The output has the same GBIX + PVRT header as DOSPVR's, so Manifest's
files and these are interchangeable.
"""
import struct, sys, zlib

# ---------------------------------------------------------------- PNG I/O --

def read_png(path):
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        sys.exit('%s: not a PNG file' % path)
    pos, idat, plte, trns = 8, b'', None, None
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b'IHDR':
            w, h, depth, ctype, _, _, interlace = struct.unpack('>IIBBBBB', body)
        elif kind == b'PLTE':
            plte = body
        elif kind == b'tRNS':
            trns = body
        elif kind == b'IDAT':
            idat += body
    if depth != 8 or interlace:
        sys.exit('%s: only 8-bit, non-interlaced PNGs (save it again as 24/32-bit)' % path)
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:   line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    px = []
    for line in rows:
        for x in range(w):
            if ctype == 6:   px.append(tuple(line[x * 4:x * 4 + 4]))
            elif ctype == 2: px.append(tuple(line[x * 3:x * 3 + 3]) + (255,))
            elif ctype == 0: px.append((line[x],) * 3 + (255,))
            elif ctype == 4: px.append((line[x * 2],) * 3 + (line[x * 2 + 1],))
            else:
                i = line[x]
                px.append(tuple(plte[i * 3:i * 3 + 3]) + ((trns[i] if trns and i < len(trns) else 255),))
    return w, h, px


def write_png(path, w, h, px):
    raw = b''.join(b'\0' + bytes(c for p in px[y * w:(y + 1) * w] for c in p) for y in range(h))
    def chunk(k, b):
        return struct.pack('>I', len(b)) + k + b + struct.pack('>I', zlib.crc32(k + b) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

# ---------------------------------------------------------------- PVR -------

def twiddle(x, y):
    """PVR twiddled order: bits of y and x interleaved, y in the low bit."""
    i, bit = 0, 0
    while (x >> bit) or (y >> bit):
        i |= ((y >> bit) & 1) << (2 * bit) | ((x >> bit) & 1) << (2 * bit + 1)
        bit += 1
    return i

PIX = {0: 'ARGB1555', 1: 'RGB565', 2: 'ARGB4444'}

def enc(p, fmt):
    r, g, b, a = p
    if fmt == 1: return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
    if fmt == 2: return (a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4
    return (1 << 15 if a >= 128 else 0) | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3

def dec(v, fmt):
    if fmt == 1: return ((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31, 255)
    if fmt == 2: return ((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12) * 17)
    return ((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31, 255 if v >> 15 else 0)

def write_pvr(path, tw, th, texels, fmt, twiddled):
    """texels(x, y) -> RGBA for the whole tw x th texture."""
    out = [0] * (tw * th)
    for y in range(th):
        for x in range(tw):
            out[twiddle(x, y) if twiddled else y * tw + x] = enc(texels(x, y), fmt)
    body = struct.pack('<BBHHH', fmt, 1 if twiddled else 9, 0, tw, th) + struct.pack('<%dH' % len(out), *out)
    open(path, 'wb').write(b'GBIX' + struct.pack('<II', 8, 0) + b'\0' * 4 + b'PVRT' + struct.pack('<I', len(body)) + body)
    print('%s: %dx%d %s %s' % (path, tw, th, PIX[fmt], 'twiddled' if twiddled else 'rectangle'))

def read_pvr(path):
    d = open(path, 'rb').read()
    p = d.find(b'PVRT')
    fmt, datafmt, _, w, h = struct.unpack('<BBHHH', d[p + 8:p + 16])
    v = struct.unpack('<%dH' % (w * h), d[p + 16:p + 16 + w * h * 2])
    tw = datafmt in (1, 2)
    return w, h, [dec(v[twiddle(x, y) if tw else y * w + x], fmt) for y in range(h) for x in range(w)]

# ---------------------------------------------------------------- main ------

def main():
    if len(sys.argv) != 4 or sys.argv[1] not in ('bg', 'font', 'icon', 'topng'):
        sys.exit(__doc__)
    mode, src, dst = sys.argv[1:]
    if mode == 'topng':
        w, h, px = read_pvr(src)
        write_png(dst, w, h, px)
        print('%s: %dx%d' % (dst, w, h))
        return
    w, h, px = read_png(src)
    get = lambda x, y: px[y * w + x] if x < w and y < h else (0, 0, 0, 0)
    if mode == 'icon':
        if w != h or w not in (8, 16, 32, 64, 128):
            sys.exit('%s: an icon must be square, 8 to 128 px (power of two), not %dx%d' % (src, w, h))
        write_pvr(dst, w, h, get, 2, True)
    elif mode == 'font':
        if (w, h) != (512, 512):
            sys.exit('%s: the font atlas must be 512x512 (Manifest layout: 24x24 cells, codes 32-255)' % src)
        write_pvr(dst, 512, 512, get, 2, True)
    elif (w, h) == (640, 480):
        write_pvr(dst, 1024, 512, get, 1, False)           # drawn 1:1, the rest unused
    elif w == h and w in (256, 512, 1024):
        write_pvr(dst, w, h, get, 1, True)                 # stretched over the screen
    else:
        sys.exit('%s: background must be 640x480 (1:1) or a square 256/512/1024 (stretched), not %dx%d' % (src, w, h))

if __name__ == '__main__':
    main()
