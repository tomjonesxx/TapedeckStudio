"""Sampling with a made-up pad the MPK doesn't reach (126), so nobody's own samples are touched. No cable needed.
usage: padtest.py outdir"""
import os, sys, time
import numpy as np
from bench import *
from screenshot import shot
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); bad = 0; SR = 44100
def view(): return r.ask().split('VIEW')[1].splitlines()[0]
def held(): return [l for l in r.info() if l.startswith(('  key', '  pad'))]
def check(what, ok, more=''):
    global bad; bad += not ok; print(('ok    ' if ok else 'WRONG ') + what, more, flush=True)
r.info(); before = held(); print(*before, sep='\n')
if any('pad 126:' in l for l in before): sys.exit('STOPPED: pad 126 is in use')
r.k.write(b'l')   # pretend the RC-505 sends our sounds back, or the recording wouldn't have them
r.send('p', wait=.8); r.send('P'); r.k.write(b'T'); time.sleep(3.2); r.send('g', 'G', wait=.8)
v = view(); check('tap SAMPLE opens trim, on Done', v.startswith(' 4 sel 2 '), v); shot(r.p, D + '/trim.png')
r.send('p', 'P'); check('one click opens assign', view().startswith(' 5')); shot(r.p, D + '/assign.png'); time.sleep(.4); shot(r.p, D + '/assign2.png')
r.send('m997E7F', wait=.8); check('the pad is confirmed', view().startswith(' 6')); shot(r.p, D + '/saved.png'); time.sleep(2.5)
now = held(); check('every other sample is still there', [l for l in now if 'pad 126' not in l] == before and len(now) == len(before) + 1, now)
r.send('R', wait=.6); r.send('m997E7F', wait=3); r.p.reset_input_buffer(); r.send('R', wait=1.5); print(r.p.read(2000).decode(errors='replace').strip().splitlines()[-1])
r.p.write(b'D'); h = b''; t = time.time()
while b'DUMP' not in h and time.time() - t < 5: h = r.p.read_until(b'\n')
n = int(h.split()[-1]); d = b''; t = time.time()
while len(d) < n and time.time() - t < 25: d += r.p.read(65536)
x = np.frombuffer(d[512:n - n % 4], '<i2').reshape(-1, 2)[:, 0] / 32768.; e = abs(x); on = int(np.argmax(e > e.max() * .2)); got = []
for k in range(3):
    s = x[on + int((k * .9 + .05) * SR):][:8192]; f = np.abs(np.fft.rfft(s * np.hanning(len(s)), 65536)); got.append(round(float(f.argmax() * SR / 65536)))
check('it plays what was sampled', all(abs(a - b) < 6 for a, b in zip(got, (330, 440, 550))), got)
r.send('p', wait=.8); r.send('P', '>')
if ' sel 2' not in view(): r.send('>')
r.send('p', 'P', wait=.5); shot(r.p, D + '/slots.png'); r.send('m997E50'); r.send('p', 'P', wait=.4); r.send('>', '>', 'p', 'P')
shot(r.p, D + '/delete_asks.png'); check('delete asks first', len(held()) == len(before) + 1); r.send('p', wait=.8); r.send('P')
r.k.write(b'X'); time.sleep(1.5); check('test pad cleared, the rest unchanged', held() == before, held())
check('no crash', 'CRASH' not in r.ask()); print('ALL OK' if not bad else f'{bad} WRONG')
