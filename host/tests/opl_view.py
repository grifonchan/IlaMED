#!/usr/bin/env python3
"""The chips a conversion sees (ILA_VGM_VIEW=1) must sound as the chip that plays: opl_view.py chip.wav view.wav
   at the same level; a third argument: the least correlation, 0.999 if none"""
import array, math, sys, wave

def channels(p):
    w = wave.open(p)
    d = array.array('h', w.readframes(w.getnframes()))
    return [d[i::w.getnchannels()] for i in range(w.getnchannels())]

worst = 1.0
for a, b in zip(channels(sys.argv[1]), channels(sys.argv[2])):
    ea, eb = sum(v * v for v in a), sum(v * v for v in b)
    if not ea and not eb: continue
    worst = min(worst, sum(x * y for x, y in zip(a, b)) / math.sqrt(ea * eb + 1e-9))
    if ea > 1e6 and not 0.8 < math.sqrt(ea / (eb + 1e-9)) < 1.25:     # a view takes its levels from the file's chips
        print('level %.2f' % math.sqrt(ea / (eb + 1e-9)))
        sys.exit(1)
print('%.4f' % worst)
sys.exit(0 if worst > (float(sys.argv[3]) if len(sys.argv) > 3 else 0.999) else 1)
