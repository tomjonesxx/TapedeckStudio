"""Play test tones from the Mac's headphone jack into LINEIN, record them on the Pico, measure the file.
usage: linetest.py <out folder>    Needs numpy. Mac volume about 50."""
import functools, glob, os, subprocess, sys, time, wave
import numpy as np, serial
print = functools.partial(print, flush=True)
out = sys.argv[1]; os.makedirs(out, exist_ok=True); SR = 44100
t = lambda s: np.arange(int(s * SR)) / SR
def tone(f, s, l=1, r=1, a=0.5):
    x = a * np.sin(2 * np.pi * f * t(s)); n = int(.01 * SR); x[:n] *= np.linspace(0, 1, n); x[-n:] *= np.linspace(1, 0, n)
    return np.stack([x * l, x * r], 1)
sil = lambda s: np.zeros((int(s * SR), 2))
FR = [40, 100, 300, 1000, 3000, 8000, 12000, 16000]
parts = [('lead', sil(1)), ('quiet', sil(5)), ('1k', tone(1000, 5)), ('gap', sil(.5)), ('left', tone(440, 2, 1, 0)), ('gap', sil(.5)),
         ('right', tone(880, 2, 0, 1)), ('gap', sil(.5))] + [(f'f{f}', tone(f, 1)) for f in FR] + [('tail', sil(1))]
sig = np.concatenate([p for _, p in parts]); src = os.path.join(out, 'tones.wav')
with wave.open(src, 'wb') as w: w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes((sig * 32767).astype('<i2').tobytes())
p = serial.Serial(glob.glob('/dev/cu.usbmodem*')[0], 115200, timeout=.3, write_timeout=3); time.sleep(.3); p.reset_input_buffer()
def cmd(c, w=.6): p.write(c); time.sleep(w); return p.read(4000).decode(errors='replace').strip()
if 'rec=1' in cmd(b'?'): sys.exit('already recording')
print(cmd(b'R', 1)); subprocess.run(['afplay', src]); print(cmd(b'R', 1.5)); p.reset_input_buffer(); p.write(b'D')
h = b''
while b'DUMP' not in h: 
    h = p.read_until(b'\n')
    if not h: sys.exit('no file came back')
n = int(h.split()[-1]); d = b''; t0 = time.time()
while len(d) < n and time.time() - t0 < 40: d += p.read(65536)
d = d[:n]; open(os.path.join(out, 'recorded.wav'), 'wb').write(d); print('fetched', len(d), 'of', n)
x = np.frombuffer(d[512:], '<i2').reshape(-1, 2) / 32768.0
# line up on the start of the 1 kHz tone
e = np.sqrt(np.convolve(x[:, 0] ** 2, np.ones(441) / 441, 'same')); pk = e.max()
if pk < 10 ** (-50 / 20): sys.exit(f'no tone arrived (loudest {20*np.log10(pk+1e-9):.1f} dBFS)')
on = np.argmax(e > pk * .3); start = on - 6 * SR; pos = 0; seg = {}
for name, q in parts:
    a, b = start + pos, start + pos + len(q); pos += len(q)
    if name not in ('gap', 'lead', 'tail'): seg[name] = x[max(0, a + SR // 5):b - SR // 5]
db = lambda v: 20 * np.log10(max(v, 1e-9)); rms = lambda v: np.sqrt(np.mean((v - v.mean(0)) ** 2, 0))
def bursts(v):  # 10 ms blocks well above the usual background
    r = np.array([v[i:i + 441].std() for i in range(0, len(v) - 440, 441)]); return (r > np.median(r) * 3.16).sum(), r.max()
def level(v, f): 
    k = np.arange(len(v)) / SR; w = np.hanning(len(v)); return 2 * abs(np.sum(v * w * np.exp(-2j * np.pi * f * k))) / w.sum() / 2 ** .5
q = seg['quiet']; print('quiet, cable in:  L %.1f  R %.1f dBFS' % tuple(map(db, rms(q))))
B = 512; dif = np.diff(q[:, 0][:len(q) // B * B].reshape(-1, B), axis=1); print('hissy blocks in quiet: %d/%d' % ((np.sqrt((dif ** 2).mean(1)) > 33 / 32768).sum(), len(dif)))
for c in (0, 1):
    v = seg['1k'][:, c]; v = v - v.mean(); k = np.arange(len(v)) / SR
    best = max(np.linspace(999, 1001, 401), key=lambda f: level(v, f))
    A = np.stack([np.sin(2 * np.pi * best * h * k) for h in range(1, 6)] + [np.cos(2 * np.pi * best * h * k) for h in range(1, 6)], 1)
    co = np.linalg.lstsq(A, v, rcond=None)[0]; am = np.hypot(co[:5], co[5:]) / 2 ** .5; resid = v - A @ co
    r = np.sqrt((resid[:len(v) // B * B].reshape(-1, B) ** 2).mean(1))
    print(f"1 kHz {'LR'[c]}: {db(am[0]):.1f} dBFS at {best:.2f} Hz, peak {db(abs(v).max()):.1f}, harmonics {db(np.sqrt((am[1:]**2).sum())/am[0]):.1f} dB, noise {db(resid.std()/am[0]):.1f} dB, worst block {db(r.max()/np.median(r)):.1f} dB over typical")
print('left only:  L %.1f  R %.1f dBFS' % (db(level(seg['left'][:, 0], 440)), db(level(seg['left'][:, 1], 440))))
print('right only: L %.1f  R %.1f dBFS' % (db(level(seg['right'][:, 0], 880)), db(level(seg['right'][:, 1], 880))))
ref = level(seg['f1000'][:, 0], 1000); print('response vs 1 kHz:', '  '.join(f'{f} Hz {db(level(seg[f"f{f}"][:, 0], f) / ref):+.1f}' for f in FR))
n, m = bursts(q[:, 0]); print(f'ticks in quiet: {n}, loudest 10 ms {db(m):.1f} dBFS')
Q = q[:, 0] - q[:, 0].mean(); S = np.abs(np.fft.rfft(Q * np.hanning(len(Q)))) * 2 / np.hanning(len(Q)).sum() / 2 ** .5; F = np.fft.rfftfreq(len(Q), 1 / SR)
top = []; T = S.copy()
for _ in range(6): i = T.argmax(); top.append(f'{F[i]:.0f} Hz {db(T[i]):.0f}'); T[max(0, i - 40):i + 40] = 0
print('loudest in the quiet part:', ', '.join(top))
