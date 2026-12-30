"""Plays the newest recording from the menu and compares what comes out with the file. usage: playtest.py rec.npy outdir [row]"""
import sys, time
import numpy as np
from bench import *
from screenshot import shot
want = np.load(sys.argv[1]).astype(float); D = sys.argv[2]; SR = 44100; r = Rig(); bad = 0
def check(w, ok, more=''):
    global bad; bad += not ok; print(('ok    ' if ok else 'WRONG ') + w, more, flush=True)
r.send('p', wait=.8); r.send('P', '<')
if ' sel 1' not in r.ask(): r.send('<')
r.send('p', 'P')
for _ in range(20):
    time.sleep(.5)
    if 'files 0' not in r.ask(): break
row = '>' * int(sys.argv[3]) if len(sys.argv) > 3 else ''   # where the file is on the first page
time.sleep(1); r.send(*row)
for tries in range(3):   # the download over USB can drop bytes; the end marker shows whether it did
    r.k.reset_input_buffer(); r.k.write(b'o4'); time.sleep(.3); r.send('p', 'P', wait=2)
    if not tries: shot(r.p, D + '/playing.png', 1); print(r.ask())
    b = b''; t = time.time()
    while time.time() - t < 12:
        b += r.k.read(4096); i = b.find(b'DUMP ')
        if i >= 0:
            j = b.find(b'\n', i)
            if j > 0 and len(b) >= j + 5 + int(b[i + 5:j]): break
    if b[j + 1 + int(b[i + 5:j]):][:4] == b'\nEND': break
    print('download dropped bytes, trying again'); r.send('>', 'p', 'P', wait=.5); r.send('p', 'P', wait=1.5); r.send('p', 'P') if 0 else None
    r.send('p', wait=.8); r.send('P', '<'); r.send(*([] if ' sel 1' in r.ask() else ['<'])); r.send('p', 'P', wait=3.5); r.send(*row)
else: sys.exit('no clean download')
n = int(b[i + 5:j]); got = np.frombuffer(b[j + 1:j + 1 + n], '<i2').reshape(-1, 2).astype(float)
np.save(D + '/got.npy', got.astype('<i2')); m = min(len(got), len(want)); N = 1 << 20
lag = int(np.fft.irfft(np.fft.rfft(got[:, 0], N) * np.conj(np.fft.rfft(want[:, 0], N)), N).argmax()); lag -= N * (lag > N // 2)
L = min(len(got) - lag, len(want)); e = got[lag:lag + L] - want[:L]
db = lambda x: 20 * np.log10(np.sqrt((x ** 2).mean()) / 32768 + 1e-9)
worst = max(db(e[k:k + 2205]) for k in range(0, L - 2205, 2205))
check('playback matches the file', L > 2.5 * SR and worst < -50, f'{L / SR:.1f} s compared, file {db(want[:L]):.1f} dBFS, difference {db(e):.1f}, worst 50 ms {worst:.1f}')
# recording takes over from playback
time.sleep(1); r.send('p', wait=.8); r.send('P'); time.sleep(.2); r.info()
r.send('<')
if ' sel 1' not in r.ask(): r.send('<')
r.send('p', 'P'); time.sleep(4); r.send(*row, 'p', 'P', wait=2); a = r.ask(); i = r.info(); check('no gaps while playing', any('gaps 0' in l and ' 0 bad, 0 missing' in l for l in i), i[-1])
r.p.reset_input_buffer(); r.send('R', wait=2); c = r.ask(); check('recording stops playback', 'play 1' in a and 'play 0' in c and 'rec=1' in c)
r.p.reset_input_buffer(); r.send('R', wait=1); l = r.p.read(2000).decode(errors='replace').strip().splitlines()[-1]; check('that recording is complete', ' 0 lost' in l, l)
r.send('p', wait=.8); r.send('P'); print('ALL OK' if not bad else f'{bad} WRONG')
