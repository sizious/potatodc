"""ginboot_inv.py IN OUT - write GinBoot with every bit inverted, padded to 4 bytes.

GINXFER.BIN overwrites any Ginsu context ("SNIG" block) it finds in a program
it loads; inverted, the copy of GinBoot inside PotatoDC is not found.
"""
import sys

data = open(sys.argv[1], 'rb').read()
# GinBoot runs from 0x8C010000 and may use up to 0x8C02C000 (src/dc/platform.c:
# PROGRAM_START, GINBOOT_AREA_END)
GINBOOT_MAX = 0x8C02C000 - 0x8C010000
if len(data) > GINBOOT_MAX:
    sys.exit('GinBoot is %d bytes: more than the 0x%X it may use' % (len(data), GINBOOT_MAX))
data += b'\0' * (-len(data) % 4)
open(sys.argv[2], 'wb').write(bytes(b ^ 0xFF for b in data))
print('GinBoot: %d bytes, %s' % (len(data), 'has a SNIG block' if b'SNIG' in data else 'no SNIG block'))
