"""Noise while recording, per firmware mode. usage: sdtest.py <label> <step> [step...]
step = name=commands ('-' for none), sent before recording; name starting 'idle' does not record.
Commands: y dry run, g next SD pin drive (first press = weakest), wRRVV codec register."""
import array, math, os, sys, time, wave
import serial
import audiotest as A

def db(v): return 20 * math.log10(max(v, 1e-9) / 32768)

def grab(s, secs):
    s.read(1_000_000); s.write(b'd%d' % secs)
    b = b''; t0 = time.time()
    while b'DUMP ' not in b or b'\n' not in b[b.index(b'DUMP '):]:
        b += s.read(4096)
        if time.time() - t0 > 15: raise SystemExit('no capture: %r' % b[-200:])
    i = b.index(b'DUMP '); j = b.index(b'\n', i); n = int(b[i + 5:j]); d = b[j + 1:]
    t0 = time.time()
    while len(d) < n:
        d += s.read(n - len(d))
        if time.time() - t0 > 30: raise SystemExit('short capture')
    return d[:n]

def report(name, data):
    os.makedirs(A.OUT, exist_ok=True)
    with wave.open(os.path.join(A.OUT, f'sd_{name}.wav'), 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(A.SR); w.writeframes(data)
    v = array.array('h', data); out = []
    for c in (0, 1):
        x = v[c::2]; m = sum(x) / len(x)
        d = [x[i + 1] - x[i] for i in range(len(x) - 1)]
        out.append('%s rms %6.1f peak %6.1f crackle(HF) %6.1f jumps>100: %5d' % (
            'LR'[c], db(math.sqrt(sum((a - m) ** 2 for a in x) / len(x))), db(max(abs(a - m) for a in x)),
            db(math.sqrt(sum(e * e for e in d) / len(d))), sum(abs(e) > 100 for e in d)))
    print(f'{name:16s} ' + ' | '.join(out), flush=True)

s = serial.Serial(A.PORT, 921600, timeout=0.2); s.dtr = False; s.rts = False
time.sleep(5)
boot = s.read(200000).decode(errors='replace')
print('SD ok' if 'SD OK' in boot else 'SD NOT OK', '| phone connected' if 'phone connected' in boot else '| no phone')
label = sys.argv[1]
for step in sys.argv[2:]:
    name, cmds = step.split('=')
    if cmds != '-':
        s.write(cmds.encode()); time.sleep(0.5)
        print('   ', [l for l in s.read(100000).decode(errors='replace').splitlines() if any(k in l for k in ('dry', 'drive', 'reg'))])
    rec = not name.startswith('idle')
    if rec: s.write(b'r'); time.sleep(1)
    report(f'{label}_{name}', grab(s, 3))
    if rec: s.write(b'r'); time.sleep(1)
