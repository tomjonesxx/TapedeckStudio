"""List short noise bursts in a recording of silence. usage: bursts.py file.wav"""
import sys, numpy as np
x = np.frombuffer(open(sys.argv[1], 'rb').read()[512:], '<i2').reshape(-1, 2).astype(float); v = x[:, 0] - x[:, 0].mean()
r = np.array([v[i:i + 441].std() for i in range(0, len(v) - 440, 441)]); db = lambda a: 20 * np.log10(a / 32768)
b = np.where(r > np.median(r) * 3.16)[0]
print(f'{len(r)/100:.0f} s: total {db(v.std()):.1f}, typical {db(np.median(r)):.1f}, loudest 10 ms {db(r.max()):.1f} dBFS, {len(b)} bursts')
print([(round(float(i) / 100, 2), round(float(db(r[i])), 1)) for i in b][:40])
e = r - r.mean(); S = np.abs(np.fft.rfft(e * np.hanning(len(e)))); f = np.fft.rfftfreq(len(e), .01); S[f < .3] = 0
print('strongest repeat rates:', [(round(float(f[i]), 2), 'Hz', round(float(S[i] / np.median(S)), 1)) for i in np.argsort(S)[-4:][::-1]])
