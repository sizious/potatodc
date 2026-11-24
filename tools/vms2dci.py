#!/usr/bin/env python3
"""
vms2dci.py - convert between VMS (+VMI) and DCI (Nexus memory card dump).

  vms2dci.py in.vms out.dci [NAME] [game|data]
      Name and type come from the .VMI next to in.vms when there is one
      (VMU file name at $58, mode at $64), else from the arguments (default:
      the file name, and "game" if the VMS looks like one, as PotatoDC decides:
      vmue_looks_like_game() in src/core/vmu_image.c).
  vms2dci.py -d in.dci out.vms
      The other way (what PotatoDC does when it loads a .DCI).

DCI = the 32-byte VMU directory entry, then the blocks with every group of 4
bytes reversed.
"""
import os, struct, sys, time

def bcd(v):
    return (v // 10) << 4 | (v % 10)

def swap4(b):
    return b''.join(b[i:i + 4][::-1] for i in range(0, len(b), 4))

# The same test as vmue_looks_like_game() (src/core/vmu_image.c)
GAME_HEADER = 0x200                     # a game's VMS header, after the vectors
HEADER_SIZE = 0x80
JUMPS = {0x21, 0x01, 0x11, 0xA0, 0xB0} | set(range(0x28, 0x30))   # JMPF BR BRF RET RETI JMP
VECTORS = [0] + list(range(0x03, 0x4C, 8))                         # $00, $03, $0B ... $4B

def header_text(p, min_chars):
    """ASCII or half-width katakana, from the first NUL on only padding"""
    chars, ended = 0, False
    for c in p[:16]:
        if c == 0x00:
            ended = True
            continue
        if ended and c != 0x20:
            return False
        if 0x20 <= c <= 0x7E or 0xA1 <= c <= 0xDF:
            if c != 0x20:
                chars += 1
        else:
            return False
    return chars >= min_chars

def looks_like_game(d):
    """vector table of jumps, or code at the start and a header at $200 (Snaky)"""
    if len(d) < GAME_HEADER + HEADER_SIZE:
        return False
    if sum(1 for a in VECTORS if d[a] in JUMPS) >= 8:
        return True
    return not header_text(d, 4) and header_text(d[GAME_HEADER:], 1)   # 4: not two stray bytes of code

def to_dci(src, dst, name=None, kind=None):
    vms = open(src, 'rb').read()
    copy_protect = 0
    vmi = os.path.splitext(src)[0] + '.VMI'
    if not os.path.exists(vmi):
        vmi = os.path.splitext(src)[0] + '.vmi'
    if os.path.exists(vmi):
        v = open(vmi, 'rb').read()
        name = name or v[0x58:0x64].decode('latin1').rstrip('\0 ')
        mode = v[0x64] | v[0x65] << 8
        kind = kind or ('game' if mode & 2 else 'data')
        copy_protect = 0xFF if mode & 1 else 0
    name = (name or os.path.splitext(os.path.basename(src))[0]).upper()[:12]
    kind = kind or ('game' if looks_like_game(vms) else 'data')
    blocks = (len(vms) + 511) // 512
    vms += b'\0' * (blocks * 512 - len(vms))
    t = time.localtime()
    stamp = bytes(bcd(x) for x in (t.tm_year // 100, t.tm_year % 100, t.tm_mon, t.tm_mday,
                                   t.tm_hour, t.tm_min, t.tm_sec, t.tm_wday))
    head = struct.pack('<BBH12s8sHH4x', 0xCC if kind == 'game' else 0x33, copy_protect, 0,
                       name.encode('latin1').ljust(12, b' '), stamp, blocks, 1 if kind == 'game' else 0)
    open(dst, 'wb').write(head + swap4(vms))
    print('%s: %s %-12s %d blocks' % (dst, kind, name, blocks))

def from_dci(src, dst):
    d = open(src, 'rb').read()
    if len(d) < 32 + 512 or d[0] not in (0x33, 0xCC):
        sys.exit('%s: not a DCI file' % src)
    blocks = d[0x18] | d[0x19] << 8
    open(dst, 'wb').write(swap4(d[32:32 + blocks * 512]))
    print('%s: %s %s %d blocks' % (dst, 'game' if d[0] == 0xCC else 'data',
                                   d[4:16].decode('latin1').rstrip(), blocks))

if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == '-d':
        from_dci(a[1], a[2])
    elif 2 <= len(a) <= 4:
        to_dci(a[0], a[1], a[2] if len(a) > 2 else None, a[3] if len(a) > 3 else None)
    else:
        sys.exit(__doc__)
