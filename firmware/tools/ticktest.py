"""Bluetooth ticks: capture 3 s of quiet at each radio setting and compare. Keep the source silent."""
import re, sys, time, numpy as np, serial
k = serial.Serial(); k.port = '/dev/cu.usbserial-0001'; k.baudrate = 921600; k.timeout = .1; k.dtr = False; k.rts = False; k.open()
k.rts = True; time.sleep(.1); k.rts = False; time.sleep(4); k.read(100000)
db = lambda v: 20 * np.log10(max(v, 1e-9) / 32768)
def cap(name):
    k.write(b'd3'); b = b''; t = time.time()
    while b'DUMP ' not in b and time.time() - t < 6: b += k.read(4096)
    while b'\n' not in b[b.find(b'DUMP '):]: b += k.read(64)
    if b'phone connected' in b: print('! phone connected')
    i = b.find(b'DUMP '); j = b.find(b'\n', i) + 1; n = int(b[i + 5:j]); d = b[j:]; t = time.time()
    while len(d) < n and time.time() - t < 10: d += k.read(65536)
    x = np.frombuffer(d[:n // 4 * 4], '<i2').reshape(-1, 2)[:, 0].astype(float); x -= x.mean()
    r = np.array([x[a:a + 441].std() for a in range(0, len(x) - 440, 441)])
    print(f'{name:22s} total {db(x.std()):.1f}  typical {db(np.median(r)):.1f}  loudest 10 ms {db(r.max()):.1f}  ticks {(r > np.median(r) * 3.16).sum()}', flush=True)
for a in sys.argv[1:]:
    name, c = a.split('='); 
    if c != '-':
        k.write(c.encode()); time.sleep(.5); m = re.findall(r'BLE [^\r\n]*', k.read(8000).decode(errors='replace')); name += ' ' + ' '.join(m[-1:])
    cap(name)
