#!/usr/bin/env python3
"""A made-up ROM zip for the Chip Lab's "ROM waves..." (no game data): a 256-byte PROM of eight smooth waves among
other 256-byte 4-bit members (a jumpy "colour table") and a program ROM, stored and deflated.
   make_wsg_zip.py out.zip   -> prints the first wave as ilarender wsgrom does"""
import random, sys, zipfile

waves = bytes(min(15, abs(15 - ((i % 32) * (w + 1)) % 30)) for w in range(8) for i in range(32))
rnd = random.Random(7)
colour = bytes(rnd.randrange(16) for _ in range(256))
prog = bytes(rnd.randrange(256) for _ in range(4096))
with zipfile.ZipFile(sys.argv[1], 'w') as z:
    z.writestr('game/colour.4a', colour, zipfile.ZIP_DEFLATED)
    z.writestr('prog.6e', prog, zipfile.ZIP_STORED)
    z.writestr('waves.1m', waves, zipfile.ZIP_DEFLATED)
print('wave 0: ' + ' '.join('%X' % v for v in waves[:32]))
