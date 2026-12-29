"""Is anything missing from a recording when the card stalls or packets are damaged? Plays noise, which shows
exactly where in time each moment of the recording comes from. Needs the Mac's sound going into LINEIN. usage: losstest.py outdir"""
import glob, os, re, subprocess, sys, time, wave
import numpy as np, serial
D = sys.argv[1]; os.makedirs(D, exist_ok=True); SR = 44100; bad = 0
ref = (np.random.default_rng(5).normal(0, 3000, SR * 24)).clip(-15000, 15000).astype('<i2')
w = wave.open(D + '/noise.wav', 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(np.repeat(ref, 2).tobytes()); w.close()
p = serial.Serial(glob.glob('/dev/cu.usbmodem*')[0], 115200, timeout=.3, write_timeout=3)
def run(name, steps, breaks=0, cut=0):
    global bad
    pl = subprocess.Popen(['afplay', D + '/noise.wav']); time.sleep(1); p.reset_input_buffer(); p.write(b'R')
    for wait, key in steps: time.sleep(wait); p.write(key)
    time.sleep(2.5); log = p.read(6000).decode(errors='replace'); pl.kill(); stop = [l for l in log.splitlines() if l.startswith('STOP')]
    p.write(b'D'); h = b''; t = time.time()
    while not h.startswith(b'DUMP') and time.time() - t < 5: h = p.readline()
    n = int(h.split()[-1]); d = b''; t = time.time()
    while len(d) < n and time.time() - t < 30: d += p.read(min(65536, n - len(d)))
    x = np.frombuffer(d[512:512 + (len(d) - 512) // 4 * 4], '<i2').reshape(-1, 2)[:, 0].astype(float); W = 4096; F = np.conj(np.fft.rfft(ref.astype(float), 1 << 21)); lags = []
    c = np.fft.irfft(np.fft.rfft(x[:SR], 1 << 21) * F); g = int(c.argmax()); g = -(g - (1 << 21) if g > 1 << 20 else g)   # where in the noise it begins
    jumps = []; at = g
    if cut: x = np.delete(x, slice(SR * 2, SR * 2 + cut))   # does the check itself work?
    for k in range(0, len(x) - W, W // 2):
        s = x[k:k + W]; lo = max(0, k + at - 3000); r = ref[lo:k + at + W + 60000].astype(float); N = 1 << 17
        q = np.fft.irfft(np.fft.rfft(r, N) * np.conj(np.fft.rfft(s, N)), N)[:len(r) - W + 1]
        if len(q) < 1: break
        now = lo + int(q.argmax()) - k; good = q.max() / (np.linalg.norm(s) * np.linalg.norm(r[q.argmax():q.argmax() + W]) + 1)
        if good < .5: continue
        lags.append(now)
        if abs(now - at) > 4: jumps.append((round(k / SR, 2), now - at))
        at = now
    ok = len(jumps) == breaks and ' 0 lost' in stop[-1] and len(lags) > 50; bad += not ok
    print(('ok    ' if ok else 'WRONG ') + name, f'{len(x) / SR:.1f} s, {len(lags)} places checked, breaks {jumps}', stop[-1].split(': ')[1], flush=True)
run('a piece cut out on purpose is spotted', [(4, b'R')], breaks=1, cut=7680)
run('plain', [(5, b'R')])
run('card stalls 0.9 s, twice', [(2, b'W'), (4, b'W'), (4, b'R')])
run('damaged packets', [(2, b'Q'), (1.5, b'Q'), (2, b'R')])
run('stall just before stopping', [(4, b'W'), (.05, b'R')])
print('ALL OK' if not bad else f'{bad} WRONG')
