"""Replays a recorded selector test through the click rule in main.cpp (readButtons). usage: knobreplay.py knob.log"""
import sys
ev = {}; step = 0
for l in open(sys.argv[1], errors='replace'):
    if l.startswith('KNOBTEST now'): step = int(l.split()[-1])
    f = l.split()
    if l.startswith('E ') and len(f) == 3 and f[1].isdigit(): ev.setdefault(step, []).append((int(f[1]), f[2]))
def clicks(e, rest, phase):
    steady = False; n = count = i = 0; v = '111'
    for t in range(e[0][0] - 50000 + phase, e[-1][0] + 100000, 1000):
        while i < len(e) and e[i][0] <= t: v = e[i][1]; i += 1
        low = v[2] == '0' and (not rest or steady or v[:2] != '00')
        if low == steady: count = 0
        else:
            count += 1
            if count >= (60 if rest and low and v[:2] != '11' else 12): steady = low; count = 0; n += steady
    return n
for s in sorted(ev):   # try every way the 1 ms checks could line up with the signals
    print('step', s, 'clicks: old rule', sorted({clicks(ev[s], 0, p) for p in range(0, 1000, 100)}), ' new rule', sorted({clicks(ev[s], 1, p) for p in range(0, 1000, 100)}))
