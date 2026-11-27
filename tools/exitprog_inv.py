"""exitprog_inv.py IN OUT - write the exit program with every bit inverted, padded to 4 bytes.

GINXFER.BIN overwrites any Ginsu context ("SNIG" block) it finds in a program
it loads; inverted, the copy of the exit program (e.g. GinBoot) inside
PotatoDC is not found.
"""
import sys

data = open(sys.argv[1], 'rb').read()
# The exit program runs from 0x8C010000, the RAM ends at 0x8D000000
# (src/dc/platform.c: PROGRAM_START, RAM_END)
EXIT_MAX = 0x8D000000 - 0x8C010000
if len(data) > EXIT_MAX:
    sys.exit('The exit program is %d bytes: more than the 0x%X it may use' % (len(data), EXIT_MAX))
data += b'\0' * (-len(data) % 4)
open(sys.argv[2], 'wb').write(bytes(b ^ 0xFF for b in data))
print('Exit program: %d bytes, %s' % (len(data), 'has a SNIG block' if b'SNIG' in data else 'no SNIG block'))
