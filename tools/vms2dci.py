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

# VMU file system values (src/core/vmu.h)
BLOCK = 512                             # VMUE_BLOCK_SIZE
NAME_LEN = 12                           # VMUE_NAME_LEN
FILE_DATA, FILE_GAME = 0x33, 0xCC       # VMUE_FILE_DATA / VMUE_FILE_GAME
COPY_PROTECTED = 0xFF                   # VMUE_COPY_PROTECTED

# DCI = a 32-byte directory entry (VMUE_DIRENT_*), then the blocks
DIRENT_SIZE = 32
DIRENT_TYPE = 0x00
DIRENT_NAME = 0x04
DIRENT_BLOCKS = 0x18
DIRENT = '<BBH12s8sHH4x'                # type, copy, first block, name, date, blocks, header block

# VMI fields (as in src/dc/main.c)
VMI_FILENAME = 0x58                     # NAME_LEN characters
VMI_MODE = 0x64                         # 16 bits:
VMI_MODE_NOCOPY, VMI_MODE_GAME = 0x01, 0x02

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
        name = name or v[VMI_FILENAME:VMI_FILENAME + NAME_LEN].decode('latin1').rstrip('\0 ')
        mode = v[VMI_MODE] | v[VMI_MODE + 1] << 8
        kind = kind or ('game' if mode & VMI_MODE_GAME else 'data')
        copy_protect = COPY_PROTECTED if mode & VMI_MODE_NOCOPY else 0
    name = (name or os.path.splitext(os.path.basename(src))[0]).upper()[:NAME_LEN]
    kind = kind or ('game' if looks_like_game(vms) else 'data')
    blocks = (len(vms) + BLOCK - 1) // BLOCK
    vms += b'\0' * (blocks * BLOCK - len(vms))
    t = time.localtime()
    stamp = bytes(bcd(x) for x in (t.tm_year // 100, t.tm_year % 100, t.tm_mon, t.tm_mday,
                                   t.tm_hour, t.tm_min, t.tm_sec, t.tm_wday))
    head = struct.pack(DIRENT, FILE_GAME if kind == 'game' else FILE_DATA, copy_protect, 0,
                       name.encode('latin1').ljust(NAME_LEN, b' '), stamp, blocks, 1 if kind == 'game' else 0)
    open(dst, 'wb').write(head + swap4(vms))
    print('%s: %s %-12s %d blocks' % (dst, kind, name, blocks))

def from_dci(src, dst):
    d = open(src, 'rb').read()
    if len(d) < DIRENT_SIZE + BLOCK or d[DIRENT_TYPE] not in (FILE_DATA, FILE_GAME):
        sys.exit('%s: not a DCI file' % src)
    blocks = d[DIRENT_BLOCKS] | d[DIRENT_BLOCKS + 1] << 8
    open(dst, 'wb').write(swap4(d[DIRENT_SIZE:DIRENT_SIZE + blocks * BLOCK]))
    print('%s: %s %s %d blocks' % (dst, 'game' if d[DIRENT_TYPE] == FILE_GAME else 'data',
                                   d[DIRENT_NAME:DIRENT_NAME + NAME_LEN].decode('latin1').rstrip(), blocks))

if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == '-d':
        from_dci(a[1], a[2])
    elif 2 <= len(a) <= 4:
        to_dci(a[0], a[1], a[2] if len(a) > 2 else None, a[3] if len(a) > 3 else None)
    else:
        sys.exit(__doc__)
