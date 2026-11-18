"""ginboot_inv.py IN OUT - write GinBoot with every bit inverted, padded to 4 bytes.

GINXFER.BIN overwrites any Ginsu context ("SNIG" block) it finds in a program
it loads; inverted, the copy of GinBoot inside PotatoDC is not found.
"""
import sys

data = open(sys.argv[1], 'rb').read()
if len(data) > 0x1C000:
    sys.exit('GinBoot is %d bytes: more than the 0x1C000 it may use' % len(data))
data += b'\0' * (-len(data) % 4)
open(sys.argv[2], 'wb').write(bytes(b ^ 0xFF for b in data))
print('GinBoot: %d bytes, %s' % (len(data), 'has a SNIG block' if b'SNIG' in data else 'no SNIG block'))
