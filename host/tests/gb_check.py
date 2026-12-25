#!/usr/bin/env python3
"""gb_check.py chip.wav module.wav report.txt: the checks of make_gb_vgm.py's file. chip.wav is `ilarender vgm`,
module.wav `ilarender render` of its conversion, report.txt what `ilarender vgm2ilmd` printed. Prints what fails."""
import sys, wave, array, math

def load(p):
    w = wave.open(p); r = w.getframerate(); c = w.getnchannels()
    a = array.array('h', w.readframes(w.getnframes()))
    return r, [a[i::c] for i in range(c)] if c == 2 else [a, a]

def rms(ch, r, t0, t1):
    s = ch[int(t0 * r):int(t1 * r)]
    if not s: return 0.0
    m = sum(s) / len(s)                                   # each window without its mean: the chip's DC steps
    return math.sqrt(sum((x - m) ** 2 for x in s) / len(s))

def mono(lr):
    return [(a + b) / 2 for a, b in zip(lr[0], lr[1])]

bad = []
rc, chip = load(sys.argv[1]); rm, mod = load(sys.argv[2])
cm, mm = mono(chip), mono(mod)
db = lambda a, b: 20 * math.log10((a + 1e-3) / (b + 1e-3))
if rms(cm, rc, 0, 7) < 500: bad.append('chip silent')
if db(rms(cm, rc, 0.02, 0.1), rms(cm, rc, 0.55, 0.65)) < 6: bad.append('chip: the envelope does not fall')
if db(rms(cm, rc, 0.82, 0.9), rms(cm, rc, 1.0, 1.5)) < 30: bad.append('chip: the length counter does not end the note')
if db(rms(cm, rc, 1.62, 1.7), rms(cm, rc, 2.2, 2.38)) < 30: bad.append('chip: the sweep does not overflow')
if db(rms(chip[0], rc, 6.45, 6.95), rms(chip[1], rc, 6.45, 6.95)) < 30: bad.append('chip: NR51 left only is not')
# the module against the chip: the level of every 50 ms, where the chip sounds
e = []
t = 0.0
while t < 7.0:
    a, b = rms(cm, rc, t, t + 0.05), rms(mm, rm, t, t + 0.05)
    e.append((a, b)); t += 0.05
top = max(a for a, b in e)
# a window where the chip starts or stops (10 dB from a neighbour) holds an edge the row grid (11 ms) may move by a
# few ms: the module ends a note on its row, the chip 8 ms into the window (2.80 s): not a fault of the conversion
edge = lambda i: any(0 <= j < len(e) and abs(db(e[i][0], e[j][0])) > 10 for j in (i - 1, i + 1))
sel = [(a, b) for i, (a, b) in enumerate(e) if a > top / 30 and not edge(i)]
la = [20 * math.log10(a + 1) for a, b in sel]; lb = [20 * math.log10(b + 1) for a, b in sel]
n = len(sel); ma = sum(la) / n; mb = sum(lb) / n
cov = sum((x - ma) * (y - mb) for x, y in zip(la, lb))
corr = cov / math.sqrt(sum((x - ma) ** 2 for x in la) * sum((y - mb) ** 2 for y in lb) + 1e-9)
quiet = sum(1 for a, b in e if a < top / 300 and b > top / 30)
if corr < 0.9: bad.append('module envelope against the chip %.3f' % corr)
if quiet: bad.append('module sounds in %d windows where the chip is silent' % quiet)
if abs(mb - ma) > 4: bad.append('module level %+.1f dB from the chip' % (mb - ma))
if db(rms(mod[0], rm, 6.45, 6.95), rms(mod[1], rm, 6.45, 6.95)) < 12: bad.append('module: the left-only part is not on the left')
want = {'GameBoy ch1': 3, 'GameBoy ch2': 2, 'GameBoy ch3': 2, 'GameBoy ch4': 2}
got = {}
for line in open(sys.argv[3], errors='replace'):
    p = line.split()
    if len(p) >= 4 and p[0] == 'GameBoy' and p[2] == 'notes': got[p[0] + ' ' + p[1]] = int(p[3])
for k, v in want.items():
    if got.get(k) != v: bad.append('%s: %s notes, not %d' % (k, got.get(k), v))
print('envelope %.3f, level %+.1f dB' % (corr, mb - ma))
for b in bad: print('FAIL', b)
sys.exit(1 if bad else 0)
