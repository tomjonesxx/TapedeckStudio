"""2x and scrubbing, on a longer recording. usage: fasttest.py rec.npy row   (row = its place on the first page, from 0)"""
import re, sys, time
import numpy as np
from bench import *
want = np.load(sys.argv[1]).astype(float); r = Rig(); bad = 0; click = ('p', 'P')
def st():
    m = re.search(r'play (\d) (\d+)/(\d+) ms .*fast (\d)', r.ask()); return tuple(map(int, m.groups()))
def rate():
    t = time.time(); a = st(); time.sleep(2); u = time.time(); b = st(); return (b[1] - a[1]) / 1000 / (u - t), a, b
def check(w, ok, more=''):
    global bad; bad += not ok; print(('ok    ' if ok else 'WRONG ') + w, more, flush=True)
def grab(secs):
    r.k.reset_input_buffer(); r.k.write(b'o%d' % secs); b = b''; t = time.time()
    while time.time() - t < secs * 3 + 3:
        b += r.k.read(4096); i = b.find(b'DUMP '); j = b.find(b'\n', i) if i >= 0 else -1
        if j > 0 and len(b) >= j + 5 + int(b[i + 5:j]):
            n = int(b[i + 5:j]); return np.frombuffer(b[j + 1:j + 1 + n], '<i2').reshape(-1, 2).astype(float) if b[j + 1 + n:][:4] == b'\nEND' else None
db = lambda x: 20 * np.log10(np.sqrt((x ** 2).mean()) / 32768 + 1e-9)
def compare(what, g, w):
    if g is None: return None
    N = 1 << 20; c = np.fft.irfft(np.fft.rfft(w[:, 0], N) * np.conj(np.fft.rfft(g[:, 0], N)), N); best = None
    for _ in range(12):      # a repeated sound lines up in several places: take the one that fits best
        at = int(c.argmax()); c[max(0, at - 50):at + 50] = -1e30; n = min(len(g), len(w) - at)
        if n <= 30000: continue
        e = g[:n] - w[at:at + n]; worst = max(db(e[k:k + 2205]) for k in range(0, n - 2205, 2205))
        if best is None or worst < best[0]: best = worst, n
    worst, n = best or (0, 0)
    check(what, n > 30000 and worst < -50, f'{n / 44100:.1f} s compared, sound {db(g[:n]):.1f} dBFS, worst difference {worst:.1f}'); return True
r.send('p', wait=.8); r.send('P', '<', *click, wait=4); r.send(*('>' * int(sys.argv[2])), *click, wait=.6); print(st(), 'file is', len(want) // 44.1, 'ms')
def start():   # to the beginning, ending up on Play/Pause
    r.send(*'<<<', *click, *('<' * 45), *click, '>', wait=.4)
def paused(): 
    if st()[0]: r.send(*'<<<', '>', *click)
v, a, b = rate(); check('normal speed', abs(v - 1) < .08, f'{v:.2f}')
start(); r.send(*click); a = st(); time.sleep(.5); b = st(); check('pauses', not a[0] and a[1] == b[1], (a, b))
start(); b = st(); check('scrubs to the start while paused', b[1] < 100 and not b[0], b)
r.send('<', *click, *('>' * 6), wait=.5); b = st(); check('scrubs forward while paused', b[1] > 500 and not b[0], b); r.send(*click)
r.send('>', '>', *click, '<'); start(); r.send(*click); v, a, b = rate(); check('2x', abs(v - 2) < .15, f'{v:.2f}')
dec = (want[:len(want) // 2 * 2:2] + want[1::2][:len(want) // 2]) / 2
for i in range(4):
    paused(); start(); r.k.write(b'v'); r.send(*click, wait=.2)
    if compare('2x sound matches the file', grab(2), dec): break
    print('download dropped bytes, again')
else: bad += 1; print('WRONG no clean download')
paused(); r.send('>', *click, '<'); check('back to normal speed', not st()[2 + 1])
for i in range(4):
    paused(); start(); r.send(*click, wait=.3); r.send('<', *click); a = st(); r.send('>', '>', '>', wait=.5); b = st(); r.send(*click)
    if not i: check('scrubs while playing', b[0] and b[1] > a[1] + 800, (a, b))
    if compare('sound after a scrub matches', grab(2), want): break
    print('download dropped bytes, again')
else: bad += 1; print('WRONG no clean download')
i = [l for l in r.info() if 'link' in l]; check('link clean', ' 0 bad, 0 missing' in i[0], i[0])
r.send('p', wait=.8); r.send('P'); print('ALL OK' if not bad else f'{bad} WRONG')
