#!/usr/bin/env python3
"""MIDI out of IlaMED vs OctaMED SoundStudio 1.03c (host/tests/octamed/midi_ref.txt, captured
from the real program in Amiberry): same messages, same order, times within 3 ms.
usage: midi_ref.py path/to/ilarender"""
import os, subprocess, sys
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'octamed')
ref, cur = {}, None
for line in open(os.path.join(here, 'midi_ref.txt')):
    if line.startswith('#'): continue
    w = line.split()
    if w[0] == 'song': cur = w[1]; ref[cur] = []; continue
    ref[cur].append((float(w[0]), w[1:]))
bad = 0
for name, ev in ref.items():
    end = ev[-1][0]
    out = subprocess.run([sys.argv[1], 'midi', os.path.join(here, 'midi_%s.med' % name), '%.4f' % end],
                         capture_output=True, text=True).stdout.split('\n')
    ours = []
    for l in out:
        w = l.split()
        if len(w) < 2: continue
        # OctaMED never sends the note off of MIDI note 0 (C-1); IlaMED does (a hanging note otherwise)
        if w[1][0] == '9' and w[2] == '00' and w[3] == '00': continue
        ours.append((float(w[0]), w[1:]))
    errs = []
    for i in range(max(len(ev), len(ours))):
        a = ev[i] if i < len(ev) else None
        b = ours[i] if i < len(ours) else None
        if not a or not b or a[1] != b[1] or abs(a[0] - b[0]) > 0.003:
            errs.append('  #%d OctaMED %s  IlaMED %s' % (i, a and '%.4f %s' % (a[0], ' '.join(a[1])), b and '%.4f %s' % (b[0], ' '.join(b[1]))))
    if errs:
        bad += 1
        print('%s: %d differences' % (name, len(errs)))
        print('\n'.join(errs[:8]))
print('%d songs, %d messages: %s' % (len(ref), sum(len(e) for e in ref.values()), 'all equal' if not bad else '%d songs differ' % bad))
sys.exit(1 if bad else 0)
