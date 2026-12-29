"""The whole sampler flow through the real controls, checked by recording what comes out.
usage: flowtest.py hits.wav outdir [wait]   (tools/hits.wav: 330, 440 and 550 Hz notes)
Uses key 1 and pads 126/127, which the MPK doesn't reach, and clears them afterwards."""
import os, subprocess, sys, time
import numpy as np
from bench import *
from screenshot import shot
from sheet import sheet
hits, D = sys.argv[1:3]; os.makedirs(D, exist_ok=True); SR = 44100; r = Rig(); shots = []; bad = 0
def snap(n): f = f'{D}/b{len(shots)}_{n}.png'; shot(r.p, f, 1); shots.append(f)
def view(): return r.ask().split('VIEW')[1].splitlines()[0]
def check(what, ok, more=''):
    global bad; bad += not ok; print(('ok    ' if ok else 'WRONG ') + what, more, flush=True)
if 'wait' in sys.argv:
    t = time.time()
    while time.time() - t < 3000:
        i = [l for l in r.info() if l.startswith('link from')]
        if i and int(i[0].split()[3]) > 2: break
        time.sleep(2)
    else: sys.exit('no link')
    print('link is up', i[0]); time.sleep(8); r.info()
# A sample put on a key replaces what's on all the keys, so never run this over someone's own.
r.info(); mine = [l for l in r.info() if l.startswith('  key')]
if mine: sys.exit(f'STOPPED: there is a sample on the keys already, and this would replace it: {mine}')
# --- take the last 5 s, trim to the last note, put it on key 1
r.send('p', wait=.8); r.send('P'); subprocess.run(['afplay', hits]); r.send('g', 'G', wait=.8); v = view(); check('tap SAMPLE opens trim', v.startswith(' 4'), v); snap('trim'); check('Done is chosen', ' sel 2 ' in v)
a, b = map(int, v.split('trim ')[1].split()[0].split('-')[1:])
r.send('<', '<', 'p', 'P'); snap('editing'); n = 0
while n < 60:                                    # move START to just before the last note (1.8 s after the first)
    s = int(view().split('trim ')[1].split('-')[1])
    if s >= a + 1700: break
    r.p.write(b'>' * 1); time.sleep(.012); r.p.write(b'>'); time.sleep(.012); r.p.write(b'>'); time.sleep(.1); n += 1
r.send('p', 'P', '>', '>'); check('start moved', s >= a + 1700, view()); snap('done')
r.send('p', 'P'); check('Done opens assign', view().startswith(' 5')); snap('assign')
r.send('m90017F', wait=.7); v = view(); check('key hit is confirmed', v.startswith(' 6')); snap('saved'); r.send('m800100', wait=2.2)
check('back home', view().startswith(' 0'), view())
# --- record what the keys play
r.send('R', wait=.4); t0 = time.time(); marks = []
for name, on, off, f in (('key 1', 'm90017F', 'm800100', 550), ('an octave up', 'm900D7F', 'm800D00', 1100)):
    marks.append((name, time.time() - t0 + .4, f)); r.send(on, wait=.5); r.send(off, wait=.2)
# --- hold SAMPLE while recording: the next 5 s, stopped early
pl = subprocess.Popen(['afplay', hits]); time.sleep(.3); r.send('g', wait=1); snap('sampling'); r.send('G', wait=.9); r.send('g', 'G', wait=.5)
v = view(); check('hold SAMPLE, press to stop: trim', v.startswith(' 4'), v); snap('trim_held'); pl.wait()
r.send('p', 'P', 'm997E7F', wait=.8); check('on a pad', view().startswith(' 6')); time.sleep(2.2)
marks.append(('pad', time.time() - t0 + .4, None)); r.send('m997E7F', wait=1); r.p.reset_input_buffer(); r.send('R', wait=1.2); print(r.p.read(2000).decode(errors='replace').strip().splitlines()[-1])
r.p.write(b'D'); h = b''
while b'DUMP' not in h: h = r.p.read_until(b'\n')
n = int(h.split()[-1]); d = b''; t = time.time()
while len(d) < n and time.time() - t < 25: d += r.p.read(65536)
rec = np.frombuffer(d[512:n - n % 4], '<i2').reshape(-1, 2); np.save(D + '/rec.npy', rec); x = rec[:, 0] / 32768
for name, at, want in marks:
    s = x[int(at * SR):int((at + .7) * SR)]; e = abs(s); on = int(np.argmax(e > e.max() * .2)); g = s[on:on + 8192]
    f = np.fft.rfftfreq(65536, 1 / SR)[np.abs(np.fft.rfft(g * np.hanning(len(g)), 65536)).argmax()]
    check(name, e.max() > .1 and (want is None or abs(f / want - 1) < .012), f'{f:.1f} Hz (want {want}), peak {20 * np.log10(e.max() + 1e-9):.1f} dBFS')
# --- pads & keys: move the pad, delete the key
time.sleep(1); r.send('>', wait=.2)
if ' sel 2' not in view(): r.send('>')
r.send('p', 'P'); snap('slots'); r.send('m997E7F'); r.send('p', 'P'); snap('slot'); r.send('>', 'p', 'P'); snap('move'); r.send('m997F7F', wait=.5); check('moved', view().startswith(' 6')); snap('moved'); time.sleep(2)
i = r.info(); print('after move:', *i, sep='\n  '); check('pad 126 is now 127', any('pad 127' in l for l in i) and not any(l.startswith('  pad 126:') for l in i))
r.send('m90017F', 'm800100'); r.send('p', 'P', '>', '>', 'p', 'P'); snap('delete'); r.send('p', 'P', wait=.6); i = r.info(); check('key 1 deleted', any('SAMPLER' in l for l in i) and not any(l.startswith('  key 1:') for l in i)); print(*i, sep='\n')
r.send('p', wait=.8); r.send('P')
sheet(shots, D + '/sheet.png', 4); r.k.write(b'X'); time.sleep(1); print(*r.kit(), sep='\n'); print('ALL OK' if not bad else f'{bad} WRONG')
