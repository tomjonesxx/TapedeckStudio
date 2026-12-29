"""Real sound through LINEIN: each side alone, then drums and chords, loud. Is it the right way round, clean and untouched? Mac's
headphone socket into LINEIN. Makes one recording. usage: realtest.py outdir"""
import os, subprocess, sys, wave
import numpy as np
from bench import *
D = sys.argv[1]; os.makedirs(D, exist_ok=True); SR = 44100; bad = 0; rng = np.random.default_rng(3)
def ok(n, g, note=''):
    global bad; bad += not g; print('ok   ' if g else 'WRONG', n, note, flush=True)
def tone(f, s, a=.5): t = np.arange(int(s * SR)) / SR; return a * np.sin(2 * np.pi * f * t) * np.minimum(1, np.minimum(t, s - t) * 100)
z = np.zeros(2 * SR); t = np.arange(8 * SR) / SR; b = t % .5
music = .45 * np.exp(-b * 14) * np.sin(2 * np.pi * (50 * b + 6 * (1 - np.exp(-b * 30)))) + .3 * np.exp(-((t + .25) % .5) * 30) * rng.normal(0, .5, len(t)) + sum(.09 * np.sign(np.sin(2 * np.pi * f * t)) for f in (220, 277, 330)) * .6
music = np.clip(music / abs(music).max(), -1, 1) * .95
sig = np.stack([np.concatenate([tone(440, 2), z, music]), np.concatenate([z, tone(660, 2), music])], 1)
w = wave.open(D + '/real.wav', 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes((sig * 32767).astype('<i2').tobytes()); w.close()
r = Rig(); r.send('p', wait=.8); r.send('P'); r.send('R', wait=1.5); subprocess.run(['afplay', D + '/real.wav']); r.k.reset_input_buffer(); r.k.write(b'v'); time.sleep(.4); rep = r.kit('INPUT')
r.p.reset_input_buffer(); r.send('R', wait=1.5); stop = [l for l in r.p.read(4000).decode(errors='replace').splitlines() if l.startswith('STOP')]
r.p.write(b'D'); h = b''; q = time.time()
while b'DUMP' not in h and time.time() - q < 5: h = r.p.read_until(b'\n')
n = int(h.split()[-1]); d = b''; q = time.time()
while len(d) < n and time.time() - q < 40: d += r.p.read(65536)
x = np.frombuffer(d[512:n - n % 4], '<i2').reshape(-1, 2).astype(float) / 32768; np.save(D + '/rec.npy', x)
on = int(np.argmax(abs(x).max(1) > .02)); print('      sound starts', round(on / SR, 2), 's; levels L R', abs(x).max(0).round(3), stop, rep)
def amp(s, f): k = np.hanning(len(s)); return 2 * abs(np.sum(s * k * np.exp(-2j * np.pi * f * np.arange(len(s)) / SR))) / k.sum()
A, B = x[on + SR // 4:on + int(1.7 * SR)], x[on + int(2.25 * SR):on + int(3.7 * SR)]
db = lambda v: round(20 * np.log10(max(v, 1e-7)), 1)
l, lr, rr, rl = amp(A[:, 0], 440), amp(A[:, 1], 440), amp(B[:, 1], 660), amp(B[:, 0], 660)
ok('left is left', l > .01 and l > 30 * lr, f'left {db(l)} dB, leaks {db(lr)}'); ok('right is right', rr > .01 and rr > 30 * rl, f'right {db(rr)} dB, leaks {db(rl)}'); ok('both sides as loud', abs(db(l) - db(rr)) < 1)
for name, s, f in (('left', A[:, 0], 440), ('right', B[:, 1], 660)):
    H = [amp(s, f * k) for k in range(1, 8)]; ok(f'{name} not distorted', sum(v * v for v in H[1:]) ** .5 / H[0] < .01, f'{100 * sum(v * v for v in H[1:]) ** .5 / H[0]:.2f}%')
m = x[on + int(4.1 * SR):on + int(11.9 * SR)]; ref = music[int(.1 * SR):int(7.9 * SR)]; ok('loud part does not clip', abs(m).max() < .99, f'peak {abs(m).max():.2f}')
N = 1 << 20; c = np.fft.irfft(np.fft.rfft(m[:, 0], N) * np.conj(np.fft.rfft(ref, N)), N); ok('it is the same music', c.max() / np.linalg.norm(m[:, 0]) / np.linalg.norm(ref) > .85, f'{c.max() / np.linalg.norm(m[:, 0]) / np.linalg.norm(ref):.3f} alike')
ok('repair left it alone', any('repaired 0 and 0' in v for v in rep), rep); ok('nothing lost', ' 0 lost' in str(stop)); print('ALL OK' if not bad else f'{bad} WRONG')
