"""Record on the Pico for a while, fetch the file over USB and check it.
usage: rectest.py <seconds> [out.wav]    Leave line-in silent to judge the noise figure."""
import functools, glob, math, struct, sys, time, serial
print = functools.partial(print, flush=True)
secs = float(sys.argv[1]); out = sys.argv[2] if len(sys.argv) > 2 else None
p = serial.Serial(glob.glob('/dev/cu.usbmodem*')[0], 115200, timeout=.2, write_timeout=3)
time.sleep(.5); p.write(b'x'); time.sleep(.3); p.reset_input_buffer()
def until(word, limit):
    b = b''; t = time.time()
    while word not in b and time.time() - t < limit: b += p.read(4096)
    return b
p.write(b'?'); st = until(b'heap', 3).decode(errors='replace'); print(st.strip())
if 'rec=1' in st: sys.exit('already recording: stop it first')
t0 = time.time(); p.write(b'R'); print(until(b'REC ', 4).decode(errors='replace').strip())
time.sleep(max(0, secs - (time.time() - t0))); p.write(b'R'); wall = time.time() - t0
print(until(b'STOP', 5).decode(errors='replace').strip()); time.sleep(.3); print(p.read(500).decode(errors='replace').strip())
p.write(b'x'); print(until(b'backlog', 3).decode(errors='replace').strip()); time.sleep(.2); p.reset_input_buffer()
p.write(b'D'); b = until(b'DUMP', 4)
if b'DUMP' not in b: sys.exit(f'no file came back: {b!r}')
b += p.read_until(b'\n')
i = b.find(b'DUMP'); j = b.find(b'\n', i) + 1; size = int(b[i:j].split()[-1]); d = bytearray(b[j:]); t = time.time()
while len(d) < size and time.time() - t < 60: d += p.read(65536)
d = bytes(d[:size]); print('fetched', len(d), 'of', size)
if out: open(out, 'wb').write(d)
assert d[:4] == b'RIFF' and d[504:508] == b'data', 'bad header'
data = struct.unpack('<I', d[508:512])[0]; assert data == size - 512, f'header says {data}, file has {size - 512}'
print(f'file {data / 176400:.2f} s, pressed for {wall:.2f} s')
v = struct.unpack(f'<{data // 2}h', d[512:]); noisy = n = 0
for k in range(0, len(v) - 1024, 1024):
    L = v[k:k + 1024:2]; n += 1
    noisy += sum((a - b) ** 2 for a, b in zip(L, L[1:])) / 511 > 33 ** 2
print(f'noisy {noisy}/{n} blocks')
for c in (0, 1):
    x = v[c::2]; m = sum(x) / len(x); r = math.sqrt(sum((a - m) ** 2 for a in x) / len(x))
    print('LR'[c], f'{20 * math.log10(max(r, 1e-3) / 32768):.1f} dBFS')
