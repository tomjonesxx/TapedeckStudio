"""TapeDeck sits on both sides of the RC-505. Does it send out only its own sounds, and record only what comes in? No cables
needed: 'T' puts notes on line-in, 'l' pretends to be the RC-505. Plays pad 36, makes one recording. usage: routetest.py outdir"""
import os, sys
import numpy as np
from bench import *
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); bad = 0; SR = 44100
def ok(n, g, note=''):
    global bad; bad += not g; print('ok   ' if g else 'WRONG', n, note, flush=True)
def grab(what, *do):          # what: 'd' the recording's sound, 'o' the output's. 2 s of it
    for _ in range(4):        # the download can drop bytes
        time.sleep(1.3); r.k.reset_input_buffer(); r.k.write(what + b'2'); time.sleep(.15)
        for f in do: f()
        b = b''; t = time.time()
        while time.time() - t < 9:
            b += r.k.read(4096); i = b.find(b'DUMP '); j = b.find(b'\n', i) if i >= 0 else -1
            if j > 0 and len(b) >= j + 5 + int(b[i + 5:j]): break
        n = int(b[i + 5:j])
        if b[j + 1 + n:][:4] == b'\nEND': return np.frombuffer(b[j + 1:j + 1 + n], '<i2').reshape(-1, 2).astype(float)
    sys.exit('no clean download')
notes = lambda: r.k.write(b'T'); pad = lambda: r.send('m99247F', wait=0); top = lambda x: int(abs(x).max())
r.send('p', wait=.8); r.send('P')
a, b = grab(b'd', notes), grab(b'o', notes); ok('line-in is recorded', top(a) > 5000, top(a)); ok('and never sent out: exactly silent', top(b) == 0, top(b))
o, c = grab(b'o', pad), grab(b'd', pad); ok('a pad is sent out', top(o) > 1000, top(o)); ok('but not put in the recording here', top(c) < 200, top(c))
r.k.write(b'l'); c = grab(b'd', pad)      # now the RC-505 sends it back
N = 1 << 18; x, y = o[:, 0], c[:, 0]; q = np.fft.irfft(np.fft.rfft(y, N) * np.conj(np.fft.rfft(x, N)), N) / (x @ x); at = int(q.argmax())
rest = y - q[at] * np.roll(x, at if at < N // 2 else at - N); ok('through the 505 it is recorded once, at the same level', abs(q[at] - 1) < .03 and rest.std() < .05 * y.std(), f'{q[at]:.3f} times, leaving {rest.std() / y.std():.4f}')
r.send('R', wait=1.5); notes()
for _ in range(6): pad(); time.sleep(1.5)
notes(); time.sleep(3); r.p.reset_input_buffer(); r.send('R', wait=1.5); s = [l for l in r.p.read(3000).decode(errors='replace').splitlines() if l.startswith('STOP')]
ok('nothing lost', ' 0 lost' in str(s), s); r.p.write(b'D'); h = b''; t = time.time()
while b'DUMP' not in h and time.time() - t < 5: h = r.p.read_until(b'\n')
n = int(h.split()[-1]); d = b''; t = time.time()
while len(d) < n and time.time() - t < 40: d += r.p.read(65536)
x = np.frombuffer(d[512:n - n % 4], '<i2').reshape(-1, 2); np.save(D + '/rec.npy', x); ok('no howl: it never builds up', top(x.astype(int)) < 32000, top(x.astype(int)))
print(*r.info(), sep='\n'); ok('no crash', 'CRASH' not in r.ask()); print('ALL OK' if not bad else f'{bad} WRONG')
