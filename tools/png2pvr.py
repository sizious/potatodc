#!/usr/bin/env python3
"""
png2pvr.py - PNG <-> Sega PVR textures for PotatoDC themes (no PIL needed).

  png2pvr.py bg   in.png  MAIN.PVR    background, RGB565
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

# The PVRT header (src/dc/theme.c PVRT_*): 'PVRT', u32 length, then
# pixel format, data format, 0, width, height; the pixels at PVRT_HEADER.
# Before it, DOSPVR's 'GBIX' block: u32 length GBIX_LEN, then that many bytes.
PVRT_FIELDS = 8
PVRT_HEADER = 16
GBIX_LEN = 8
PIX_ARGB1555, PIX_RGB565, PIX_ARGB4444 = 0, 1, 2
DATA_TWIDDLED, DATA_TWIDDLED_MIPMAPS, DATA_RECT = 1, 2, 9
PIX = {PIX_ARGB1555: 'ARGB1555', PIX_RGB565: 'RGB565', PIX_ARGB4444: 'ARGB4444'}

# What PotatoDC loads (src/dc/theme.c)
SCREEN = (640, 480)            # a background drawn 1:1 ...
BG_TEX = (1024, 512)           # ... from this texture
BG_SQUARE = (256, 512, 1024)   # or a square one, stretched
FONT_TEX = 512                 # the font atlas: FONT_TEX x FONT_TEX
ICON_SIZES = (8, 16, 32, 64, 128)

def enc(p, fmt):
    r, g, b, a = p
    if fmt == PIX_RGB565: return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
    if fmt == PIX_ARGB4444: return (a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4
    return (1 << 15 if a >= 128 else 0) | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3

def dec(v, fmt):
    if fmt == PIX_RGB565: return ((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31, 255)
    if fmt == PIX_ARGB4444: return ((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12) * 17)
    return ((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31, 255 if v >> 15 else 0)

def write_pvr(path, tw, th, texels, fmt, twiddled):
    """texels(x, y) -> RGBA for the whole tw x th texture."""
    out = [0] * (tw * th)
    for y in range(th):
        for x in range(tw):
            out[twiddle(x, y) if twiddled else y * tw + x] = enc(texels(x, y), fmt)
    body = struct.pack('<BBHHH', fmt, DATA_TWIDDLED if twiddled else DATA_RECT, 0, tw, th) + struct.pack('<%dH' % len(out), *out)
    open(path, 'wb').write(b'GBIX' + struct.pack('<I', GBIX_LEN) + b'\0' * GBIX_LEN + b'PVRT' + struct.pack('<I', len(body)) + body)
    print('%s: %dx%d %s %s' % (path, tw, th, PIX[fmt], 'twiddled' if twiddled else 'rectangle'))

def read_pvr(path):
    d = open(path, 'rb').read()
    p = d.find(b'PVRT')
    fmt, datafmt, _, w, h = struct.unpack('<BBHHH', d[p + PVRT_FIELDS:p + PVRT_HEADER])
    v = struct.unpack('<%dH' % (w * h), d[p + PVRT_HEADER:p + PVRT_HEADER + w * h * 2])
    tw = datafmt in (DATA_TWIDDLED, DATA_TWIDDLED_MIPMAPS)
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
        if w != h or w not in ICON_SIZES:
            sys.exit('%s: an icon must be square, 8 to 128 px (power of two), not %dx%d' % (src, w, h))
        write_pvr(dst, w, h, get, PIX_ARGB4444, True)
    elif mode == 'font':
        if (w, h) != (FONT_TEX, FONT_TEX):
            sys.exit('%s: the font atlas must be 512x512 (Manifest layout: 24x24 cells, codes 32-255)' % src)
        write_pvr(dst, FONT_TEX, FONT_TEX, get, PIX_ARGB4444, True)
    elif (w, h) == SCREEN:
        write_pvr(dst, BG_TEX[0], BG_TEX[1], get, PIX_RGB565, False)   # drawn 1:1, the rest unused
    elif w == h and w in BG_SQUARE:
        write_pvr(dst, w, h, get, PIX_RGB565, True)        # stretched over the screen
    else:
        sys.exit('%s: background must be 640x480 (1:1) or a square 256/512/1024 (stretched), not %dx%d' % (src, w, h))

if __name__ == '__main__':
    main()
