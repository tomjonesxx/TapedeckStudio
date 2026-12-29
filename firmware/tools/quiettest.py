"""How big is the noise on LINEIN with nothing playing? Peaks are out of 32768."""
from bench import *
import numpy as np
r = Rig(); got = 0
for i in range(6):
    r.k.reset_input_buffer(); r.k.write(b'd3'); b = b''; t = time.time()
    while time.time() - t < 10:
        b += r.k.read(4096); i = b.find(b'DUMP '); j = b.find(b'\n', i) if i >= 0 else -1
        if j > 0 and len(b) >= j + 5 + int(b[i + 5:j]): break
    n = int(b[i + 5:j])
    if b[j + 1 + n:][:4] != b'\nEND': continue
    x = np.frombuffer(b[j + 1:j + 1 + n], '<i2').reshape(-1, 2).astype(float); got += 1
    print('DC', x.mean(0).round(), 'rms', x.std(0).round(1), 'peak', abs(x).max(0))
    for w in (512, 2205):
        p = abs(x[:len(x) // w * w]).reshape(-1, w, 2).max((1, 2)); print(' ', w, 'frame peaks: median %.0f  90%% %.0f  99%% %.0f  max %.0f' % (np.median(p), *np.percentile(p, [90, 99]), p.max()))
    if got == 2: break
