#!/usr/bin/env python3
"""E9x with and without a note, under EEx, with another instrument; ECx past the end of the row; a first note with 3xx.
   make_e9_mod.py out.mod"""
import struct,sys
L=[(6000,0,2,50),(3000,0,2,40)]
h=b'e9 test'.ljust(20,b'\0'); data=b''
for i in range(31):
    n,ls,ll,v=L[i] if i<2 else (0,0,2,0)
    h+=b''.ljust(22,b'\0')+struct.pack('>HBBHH',n//2,0,v,ls//2,ll//2)
    data+=bytes(int((100-k*100//n)*(1 if (k//(16+9*i))&1 else -1))&255 for k in range(n)) if n else b''
R={0:(428,1,0,0),4:(0,0,14,0x93),6:(0,0,14,0x99),10:(428,1,14,0x93),12:(0,2,14,0x92),16:(428,1,12,30),20:(0,0,14,0x94),24:(428,2,14,0x93),30:(428,1,14,0xC8),31:(428,1,0,0),32:(0,0,14,0x9F),40:(428,1,14,0x92),44:(0,0,14,0x92)}
D={20:(0,0,14,0xE2),24:(0,0,14,0xE2),40:(0,0,14,0xE1)}
P={0:(428,2,3,16),8:(381,0,3,16),40:(254,2,0,0),44:(0,0,0,0x47)}             # channel 2: the portamento on the first note; the A#2 and an arpeggio of ProTracker's table
p=b''
for r in range(64):
    for c in range(4):
        per,s,fx,a=(R if c==0 else P if c==1 else D if c==3 else {}).get(r,(0,0,0,0))
        p+=bytes([(s&0xF0)|per>>8,per&255,(s&15)<<4|fx,a])
open(sys.argv[1],'wb').write(h+bytes([1,127])+bytes(128)+b'M.K.'+p+data)
