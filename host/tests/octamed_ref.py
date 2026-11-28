#!/usr/bin/env python3
"""IlaMED vs OctaMED SoundStudio 1.03c (the original program, measured).

host/tests/octamed/omtest_main.med was built by OctaMED itself (ARexx) and
recorded direct-to-disk in Mix mode, 44.1 kHz. The recording is not kept; its
per-line measurements are kept here: playback frequency of the single test
tone (Hz, zero crossings) for the pitch / slide / 0FFD blocks, and for the
portamento / fine slide blocks of omtest_pv.med. omtest_echo.med
checks the echo level after 2F E2 / E3 / E6; omtest_syn*.med the synth script volumes (syn4: EN1 / EN2 envelopes).

usage: octamed_ref.py ilarender         (renders and compares)
       octamed_ref.py --measure rec.aiff (prints the reference table)
"""
import struct, subprocess, sys, os, tempfile, wave
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
SONG = os.path.join(HERE, 'octamed', 'omtest_main.med')
LINE = 0.12          # BPM 125, LPB 4
BLOCKS = [0, 1, 2, 3, 4, 7, 8]   # ref, 01/02, 21/22 at two pitches, 21 memory, 0FFD + hold

# frequency (Hz) per (block, line) measured on OctaMED's recording; 0 = silent
REF = {
    0: [np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.78), np.float64(130.78), np.float64(130.82), np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.78), np.float64(130.82), np.float64(130.82), np.float64(130.78), np.float64(130.82), np.float64(130.77)],
    1: [np.float64(65.65), np.float64(66.14), np.float64(66.62), np.float64(67.1), np.float64(67.59), np.float64(68.06), np.float64(68.58), np.float64(69.08), np.float64(69.61), np.float64(70.11), np.float64(70.61), np.float64(71.2), np.float64(71.71), np.float64(72.3), np.float64(72.87), np.float64(73.4), np.float64(65.12), np.float64(64.66), np.float64(64.21), np.float64(63.8), np.float64(63.32), np.float64(62.93), np.float64(62.49), np.float64(62.11), np.float64(61.68), np.float64(61.27), np.float64(60.88), np.float64(60.45), np.float64(60.08), np.float64(59.72), np.float64(59.31), np.float64(58.93)],
    2: [np.float64(65.85), np.float64(66.57), np.float64(67.33), np.float64(68.08), np.float64(68.84), np.float64(69.58), np.float64(70.33), np.float64(71.08), np.float64(71.82), np.float64(72.58), np.float64(73.33), np.float64(74.09), np.float64(74.85), np.float64(75.59), np.float64(76.32), np.float64(77.07), np.float64(263.44), np.float64(266.35), np.float64(269.4), np.float64(272.38), np.float64(275.62), np.float64(278.78), np.float64(281.95), np.float64(285.19), np.float64(288.32), np.float64(291.7), np.float64(295.11), np.float64(298.41), np.float64(301.88), np.float64(305.24), np.float64(308.77), np.float64(312.4)],
    3: [np.float64(129.94), np.float64(128.41), np.float64(127.05), np.float64(125.76), np.float64(124.42), np.float64(123.11), np.float64(121.79), np.float64(120.45), np.float64(119.15), np.float64(117.84), np.float64(116.56), np.float64(115.21), np.float64(113.95), np.float64(112.61), np.float64(111.4), np.float64(110.25), np.float64(134.37), np.float64(140.69), np.float64(147.22), np.float64(154.24), np.float64(161.59), np.float64(169.07), np.float64(177.16), np.float64(185.46), np.float64(194.27), np.float64(203.52), np.float64(213.17), np.float64(223.32), np.float64(233.84), np.float64(245.0), np.float64(256.63), np.float64(268.74)],
    4: [np.float64(131.02), np.float64(131.38), np.float64(131.82), np.float64(132.15), np.float64(132.51), np.float64(132.87), np.float64(133.27), np.float64(133.64), np.float64(134.04), np.float64(134.41), np.float64(134.74), np.float64(135.14), np.float64(135.53), np.float64(135.9), np.float64(136.28), np.float64(136.66), np.float64(130.82), np.float64(131.42), np.float64(131.95), np.float64(131.96), np.float64(131.92), np.float64(131.92), np.float64(131.92), np.float64(131.9), np.float64(131.95), np.float64(131.96), np.float64(131.96), np.float64(131.96), np.float64(131.92), np.float64(131.9), np.float64(131.9), np.float64(131.92)],
    7: [np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.78), np.float64(130.78), np.float64(164.84), np.float64(164.76), np.float64(164.76), np.float64(164.81), np.float64(164.81), np.float64(164.81), np.float64(164.81), np.float64(164.76), np.float64(196.0), np.float64(196.0), np.float64(195.94), np.float64(196.0), np.float64(196.0), np.float64(195.94), np.float64(196.0), np.float64(196.0), np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(130.78), 0.0],
    8: [np.float64(130.78), np.float64(130.82), np.float64(130.77), np.float64(130.82), np.float64(164.81), np.float64(164.79), np.float64(164.81), np.float64(164.81), np.float64(164.81), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, np.float64(96.87), np.float64(123.11), np.float64(150.74), np.float64(177.01), np.float64(203.25), np.float64(230.69), np.float64(256.85), np.float64(283.21), np.float64(395.05), np.float64(437.41), np.float64(479.53), np.float64(522.25)],
}
# omtest_pv.med: block 0 = portamento 03 (C-3 -> E-3, C-2 -> E-2), block 2 = fine slides 11 / 12
REF_PV = {
    0: [np.float64(130.78), np.float64(130.82), np.float64(133.05), np.float64(137.0), np.float64(141.03), np.float64(145.46), np.float64(150.23), np.float64(155.13), np.float64(160.36), np.float64(164.81), np.float64(164.81), np.float64(164.79), np.float64(164.81), np.float64(164.81), np.float64(164.81), np.float64(164.81), np.float64(65.41), np.float64(65.41), np.float64(65.99), np.float64(66.86), np.float64(67.87), np.float64(68.85), np.float64(69.91), np.float64(70.92), np.float64(72.08), np.float64(73.16), np.float64(74.32), np.float64(75.49), np.float64(76.81), np.float64(78.14), np.float64(78.67), np.float64(78.63)],
    2: [np.float64(131.41), np.float64(132.08), np.float64(132.65), np.float64(133.32), np.float64(133.95), np.float64(134.57), np.float64(135.23), np.float64(135.9), np.float64(130.2), np.float64(129.58), np.float64(128.99), np.float64(128.41), np.float64(127.83), np.float64(127.24), np.float64(126.68), np.float64(126.12), np.float64(65.55), np.float64(65.7), np.float64(65.87), np.float64(66.04), np.float64(66.18), np.float64(66.34), np.float64(66.48), np.float64(66.64), np.float64(65.24), np.float64(65.09), np.float64(64.93), np.float64(64.78), np.float64(64.64), np.float64(64.5), np.float64(64.31), np.float64(64.31)],
}
# omtest_syn*.med: synth instruments built by OctaMED (SY_ ARexx commands), one per block; the
# synth volume (0..64) per tick from the given tick of the song (the recordings start at tick 0;
# syn5: a note with an EN1 table after different notes on the same track)
REF_SYN = {     # (song, first tick from the song start): synth volume per tick
    ('syn', 0): [63.3, 63.3, 61.3, 59.3, 57.3, 55.4, 53.4, 51.5, 49.5, 47.4, 45.5, 43.5, 41.5, 39.6, 37.6, 35.6, 33.6, 31.6, 29.7, 27.7, 25.7, 23.7, 21.8, 19.8, 17.8, 15.8, 13.9, 11.9, 9.9, 7.9, 5.9, 4.0, 2.0, 0.0, 0.0, 0.0],
    ('syn', 192): [15.8, 15.8, 15.8, 15.8, 17.8, 17.8, 17.8, 17.8, 19.8, 19.8, 19.8, 19.8, 21.8, 21.8, 21.8, 21.8, 23.7, 23.7, 23.7, 23.8, 25.7, 25.7, 25.7, 25.7, 27.7, 27.7, 27.7, 27.7, 29.7, 29.7, 29.6, 29.7, 31.7, 31.7, 31.7, 31.6],
    ('syn', 768): [63.3, 63.3, 63.4, 63.3, 63.2, 63.3, 63.4, 63.3, 63.2, 63.3, 63.2, 63.2, 63.4, 63.3, 63.2, 63.3, 63.3, 63.2, 63.4, 63.4, 63.3, 63.2, 63.2, 63.3, 63.3, 63.4, 63.3, 63.2, 63.2, 63.4, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3],
    ('syn', 960): [63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.4, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2, 90.2],
    ('syn', 1344): [63.3, 63.3, 63.3, 63.3, 63.3, 31.7, 31.7, 31.7, 31.6, 31.6, 63.3, 63.3, 63.3, 63.3, 63.3, 31.6, 31.6, 31.6, 31.7, 31.7, 63.3, 63.3, 63.3, 63.3, 63.3, 31.6, 31.7, 31.7, 31.6, 31.6, 63.2, 63.3, 63.3, 63.3, 63.3, 31.6],
    ('syn2', 0): [15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 17.8, 17.8, 17.8, 17.8, 17.8, 17.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 21.8, 21.8, 21.8, 21.8, 21.8, 21.8, 23.7, 23.7, 23.7, 23.8, 23.7, 23.7, 25.7, 25.7, 25.7, 25.7, 25.7, 25.7],
    ('syn2', 192): [15.8, 15.8, 15.8, 15.8, 19.8, 19.8, 21.8, 21.8, 25.7, 25.7, 27.7, 27.7, 31.7, 31.7, 33.6, 33.6, 37.6, 37.6, 39.6, 39.6, 43.5, 43.5, 45.5, 45.5, 49.4, 49.5, 51.4, 51.5, 55.4, 55.4, 57.3, 57.4, 61.4, 61.3, 63.3, 63.3],
    ('syn2', 384): [63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 61.3, 61.3, 61.3, 61.3, 59.4, 59.4, 59.4, 59.3, 57.3, 57.3, 57.4, 57.4, 55.4, 55.4, 55.4, 55.4, 53.4, 53.4, 53.4, 53.4, 51.4, 51.4, 51.4, 51.4, 49.5, 49.5, 49.5, 49.4],
    ('syn2', 960): [63.3, 63.3, 63.4, 63.3, 63.2, 63.3, 63.4, 63.3, 63.3, 63.4, 63.2, 63.2, 63.4, 63.4, 63.2, 63.3, 63.3, 63.2, 63.3, 63.4, 63.3, 63.2, 63.3, 63.3, 63.3, 63.4, 63.4, 63.2, 63.2, 63.4, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3],
    ('syn2', 1344): [15.8, 15.8, 15.8, 15.8, 17.8, 17.8, 17.8, 17.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 19.8],
    ('syn3', 0): [15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8, 15.8],
    ('syn3', 192): [33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.7, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.7, 33.7, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6, 33.6],
    ('syn3', 384): [15.8, 15.8, 17.8, 17.8, 19.8, 19.8, 21.8, 21.8, 23.7, 23.7, 25.7, 25.7, 27.7, 27.7, 29.7, 29.7, 31.6, 31.6, 33.6, 33.6, 35.6, 35.6, 37.6, 37.6, 39.6, 39.6, 41.5, 41.6, 43.5, 43.5, 45.5, 45.5, 47.5, 47.5, 49.5, 49.4],
    ('syn3', 576): [63.3, 63.3, 63.3, 61.3, 61.3, 59.4, 59.4, 57.4, 57.3, 55.4, 55.4, 53.4, 53.4, 51.5, 51.4, 49.4, 49.4, 47.4, 47.5, 45.5, 45.5, 43.5, 43.5, 41.5, 41.5, 39.6, 39.6, 37.6, 37.6, 35.6, 35.6, 33.6, 33.7, 31.7, 31.6, 29.7],
    ('syn3', 768): [63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.4, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.4, 63.3, 63.3, 63.3],
    ('syn3', 960): [2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0],
    ('syn3', 1152): [31.6, 31.6, 31.6, 31.6, 27.7, 27.7, 25.7, 25.7, 21.7, 21.7, 19.8, 19.8, 15.8, 15.8, 13.8, 13.8, 9.9, 9.9, 7.9, 7.9, 4.0, 4.0, 2.0, 2.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
    ('syn3', 1344): [63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2],
    ('syn4', 0): [0.0, 63.3, 61.3, 59.3, 57.3, 55.4, 53.4, 51.5, 49.5, 47.4, 45.5, 43.5, 41.5, 39.6, 37.6, 35.6, 33.6, 31.6, 29.7, 27.7, 25.7, 23.7, 21.8, 19.8, 17.8, 15.8, 13.9, 11.9, 9.9, 7.9, 5.9, 4.0, 2.0, 31.7, 31.7, 31.6],
    ('syn4', 192): [31.7, 0.0, 2.0, 4.0, 5.9, 7.9, 9.9, 11.9, 13.8, 15.8, 17.8, 19.8, 21.8, 23.7, 25.7, 27.7, 29.6, 31.6, 33.6, 35.6, 37.6, 39.6, 41.5, 43.5, 45.5, 47.5, 49.5, 51.5, 53.4, 55.4, 57.3, 59.3, 61.4, 31.7, 31.7, 31.6],
    ('syn4', 384): [27.7, 27.7, 27.7, 63.2, 63.3, 63.3, 61.4, 61.3, 61.3, 59.3, 59.3, 59.3, 57.4, 57.4, 57.4, 55.4, 55.3, 55.4, 53.4, 53.4, 53.4, 51.4, 51.4, 51.4, 49.4, 49.5, 49.5, 47.5, 47.5, 47.4, 45.5, 45.5, 45.5, 43.6, 43.5, 43.5],
    ('syn4', 960): [63.3, 63.3, 31.6, 31.6, 35.6, 35.6, 41.6, 41.6, 47.5, 47.5, 51.4, 51.4, 57.4, 57.4, 59.4, 59.3, 61.3, 61.3, 63.3, 63.3, 63.3, 63.3, 61.3, 61.3, 59.3, 59.3, 55.4, 55.4, 51.5, 51.4, 45.4, 45.5, 39.6, 39.6, 33.6, 33.6],
    ('syn4', 1344): [63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.2, 63.3, 63.3],
    ('syn5', 93): [0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 63.2, 63.2, 63.3, 61.4, 61.4, 61.3],
    ('syn5', 285): [63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.3, 63.4, 61.3, 61.3, 61.3],
    ('syn5', 477): [19.8, 19.8, 19.8, 19.8, 19.8, 19.8, 63.3, 63.3, 63.4, 61.3, 61.3, 61.3],
    ('syn5', 669): [0.0, 0.0, 0.0, 31.6, 31.6, 31.6, 63.3, 63.3, 63.3, 61.4, 61.3, 61.3],
    ('syn5', 861): [31.7, 31.7, 31.6, 31.6, 31.6, 31.6, 63.3, 63.3, 63.3, 61.3, 61.3, 61.3],
    ('syn5', 1053): [0.0, 0.0, 0.0, 19.8, 19.8, 19.8, 63.3, 63.3, 63.3, 61.4, 61.3, 61.3],
    ('syn5', 1245): [0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
    ('syn5', 1437): [0.0, 0.0, 0.0, 43.5, 43.5, 43.6, 63.3, 63.3, 63.3, 61.3, 61.3, 61.3],
}


def rd(fn):
    w = wave.open(fn)
    return np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float).reshape(-1, w.getnchannels())


def zcf(x, rate=44100):
    s = np.signbit(x)
    idx = np.nonzero(s[:-1] & ~s[1:])[0]
    if len(idx) < 3:
        return 0.0
    t = idx + x[idx] / (x[idx] - x[idx + 1])
    return (len(t) - 1) / (t[-1] - t[0]) * rate


def main():
    exe = sys.argv[1]
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, 'o.wav')
        subprocess.run([exe, 'render', SONG, out, '40'], check=True, capture_output=True,
                       env=dict(os.environ, ILA_SEP='16'))
        a = rd(out)
    m = a.mean(1)
    o = np.nonzero(np.abs(a).max(1) > 30)[0][0]
    L = int(LINE * 44100)
    worst, bad = 0.0, []
    for bl, row in REF.items():
        for l, f_ref in enumerate(row):
            if bl == 8 and l >= 20:      # the chirp sample: its frequency moves within the window
                continue
            i0 = o + (bl * 32 + l) * L + L // 6
            i1 = o + (bl * 32 + l + 1) * L - L // 6
            f = zcf(m[i0:i1])
            if f_ref < 20 or f < 20:
                if (f_ref < 20) != (f < 20):
                    bad.append((bl, l, f_ref, f))
                continue
            e = abs(f / f_ref - 1)
            worst = max(worst, e)
            if e > 0.003:
                bad.append((bl, l, f_ref, f))
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, 'p.wav')
        subprocess.run([exe, 'render', os.path.join(HERE, 'octamed', 'omtest_pv.med'), out, '12'], check=True,
                       capture_output=True, env=dict(os.environ, ILA_SEP='16'))
        pv = rd(out)
    mp = pv.mean(1)
    op = np.nonzero(np.abs(pv).max(1) > 30)[0][0]
    for bl, row in REF_PV.items():
        for l, f_ref in enumerate(row):
            f = zcf(mp[op + (bl * 32 + l) * L + L // 6: op + (bl * 32 + l + 1) * L - L // 6])
            if f_ref < 20 or f < 20:
                continue
            e = abs(f / f_ref - 1)
            worst = max(worst, e)
            if e > 0.003:
                bad.append(('pv %d' % bl, l, f_ref, f))
    # synth scripts: volume per tick (slides, speeds, odd volumes -> even steps, envelopes,
    # the volume kept from the previous synth note), at absolute song ticks
    rendered = {}
    per = int(44100 / 130.81)
    for (song, t0), row in REF_SYN.items():
        if song not in rendered:
            with tempfile.TemporaryDirectory() as td:
                out = os.path.join(td, 's.wav')
                subprocess.run([exe, 'render', os.path.join(HERE, 'octamed', 'omtest_%s.med' % song), out, '32'], check=True,
                               capture_output=True, env=dict(os.environ, ILA_SEP='16'))
                rendered[song] = rd(out).mean(1)
        m = rendered[song]
        for k, v_ref in enumerate(row):
            c = (t0 + k) * 882 + 441
            v = np.sqrt((m[c - per: c + per] ** 2).mean()) * 1.4142 / 4096 * 64
            if abs(v - v_ref) > 0.6:
                bad.append(('synth %s tick' % song, t0 + k, v_ref, v))
    # echo: four short notes (depth 1, then 2F E2, E3, E6); first echo / note level, measured on OctaMED
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, 'e.wav')
        subprocess.run([exe, 'render', os.path.join(HERE, 'octamed', 'omtest_echo.med'), out, '5'], check=True,
                       capture_output=True, env=dict(os.environ, ILA_SEP='16'))
        e = rd(out)
    oe = np.nonzero(np.abs(e).max(1) > 30)[0][0]
    for k, want in enumerate([1 / 2, 1 / 32, 1 / 16, 1 / 2]):
        base = oe + int(k * 8 * LINE * 44100)
        lv = [np.sqrt((e[base + int(j * 0.1 * 44100): base + int(j * 0.1 * 44100) + 1500, 0] ** 2).mean()) for j in (0, 1)]
        if abs(lv[1] / lv[0] / want - 1) > 0.05:
            bad.append(('echo', k, want, lv[1] / lv[0]))
    print(f'worst pitch error {worst * 100:.3f}%, {len(bad)} lines off', end='  ')
    for b in bad[:5]:
        print(f'\n  {b[0]} {b[1]}: OctaMED {b[2]:.2f}, IlaMED {b[3]:.2f}', end='')
    print('  OK' if not bad else '  FAIL')
    sys.exit(1 if bad else 0)


main()
