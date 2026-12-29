"""Makes the sound chip's late-top-bit fault happen on purpose, during a recording and at power-on. Quiet LINEIN. Makes one recording."""
from bench import *
import numpy as np
r = Rig(); bad = 0
def ok(n, g, note=''):
    global bad; bad += not g; print('ok   ' if g else 'WRONG', n, note, flush=True)
i = r.kit('INPUT'); r.k.write(b'v'); time.sleep(.4); i = r.kit('INPUT'); ok('nothing repaired on a good start', any('repaired 0 and 0' in l for l in i), i)
r.send('p', wait=.8); r.send('P'); r.send('R', wait=2); r.k.reset_input_buffer(); r.k.write(b'z'); time.sleep(11); i = r.kit('INPUT'); ok('fault noticed, then over', len(i) >= 2 and 'repairing' in i[0] and 'clean' in i[-1], i)
r.p.reset_input_buffer(); r.send('R', wait=1.5); s = [l for l in r.p.read(4000).decode(errors='replace').splitlines() if l.startswith('STOP')]; ok('nothing lost', ' 0 lost' in str(s), s)
r.k.write(b'v'); time.sleep(.4); print('     ', r.kit('INPUT'))
r.p.write(b'D'); h = b''; t = time.time()
while b'DUMP' not in h and time.time() - t < 5: h = r.p.read_until(b'\n')
print('     ', h.decode().strip()); n = int(h.split()[-1]); d = b''; t = time.time()
while len(d) < n and time.time() - t < 40: d += r.p.read(65536)
x = abs(np.frombuffer(d[512:n - n % 4], '<i2').reshape(-1, 2).astype(int)).max(1); big = np.where(x > 2000)[0]
ok('the recording is clean', len(big) <= 25, f'{len(big)} spikes in {len(x) / 44100:.1f} s, within {(big[-1] - big[0]) / 44.1 if len(big) else 0:.1f} ms; otherwise loudest {np.sort(x)[-30]}')
import re; caught = 0; loud = []
for _ in range(10):
    r.k.reset_input_buffer(); r.k.write(b'Z'); time.sleep(4); b = r.k.read(90000).decode(errors='replace').splitlines(); i = [l for l in b if l.startswith('INPUT')]
    caught += any('bad start 1' in l for l in i) and any('good start 2' in l for l in i); loud += [max(float(m) for l in b for m in re.findall(r'-?\d+\.\d(?= dB)', l))]
ok('bad power-ons start again by themselves', caught == 10, f'{caught} of 10, last {i}'); ok('and none is heard', max(loud) < -38, loud)
a = r.ask(); ok('Pico still happy', 'linked=1' in a and 'CRASH' not in a); print('ALL OK' if not bad else f'{bad} WRONG')
