"""Compare firmware settings by how often the input turns hissy (silent source needed).
usage: noisecount.py <rounds> <secs> name=cmds [...]   cmds '-' = none; 'r' as last char records.
Each config starts from a fresh boot, so settings never carry over."""
import re, sys, time, serial
PORT='/dev/cu.usbserial-0001'
rounds, secs = int(sys.argv[1]), float(sys.argv[2])
cfg = [c.split('=') for c in sys.argv[3:]]
tot = {n: [] for n, _ in cfg}
lost = {n: [] for n, _ in cfg}
s = serial.Serial(PORT, 921600, timeout=0.1); s.dtr = False; s.rts = False
for _ in range(rounds):
    for n, cmds in cfg:
        s.rts = True; time.sleep(0.1); s.rts = False   # reset the ESP32
        time.sleep(3); s.read(100000)
        if cmds != '-':
            s.write(cmds.encode()); time.sleep(2.0)
        s.write(b'n'); time.sleep(secs)
        t = s.read(300000).decode(errors='replace')
        if cmds.endswith('r'):  # stop, and make sure the card really saved it
            s.write(b'r'); out = ''; t0 = time.time()
            while 'STOP' not in out and time.time() - t0 < 8:
                out += s.read(4096).decode(errors='replace')
            time.sleep(0.2); out += s.read(4096).decode(errors='replace')
            m = re.search(r'STOP .*?(\d+) bytes dropped', out)
            errs = {re.sub(r'^E \(\d+\) ', '', l)[:90] for l in (t + out).splitlines() if l.startswith('E (') or 'rror' in l}
            if errs: print('!', n, list(errs)[:3])
            lost[n].append(int(m[1]) if m else 'no STOP')
        v = re.findall(r'NOISE (\d+)/(\d+) rec (\d)', t)[1:]
        a = sum(int(x) for x, _, _ in v); b = sum(int(y) for _, y, _ in v) or 1
        tot[n].append(round(100 * a / b))
        if cmds.endswith('r') and any(z == '0' for *_, z in v): print('!', n, 'was not recording')
        print(f'  {n}: {tot[n][-1]}% noisy, lost {lost[n][-1] if lost[n] else "-"}', flush=True)
        if 'phone connected' in t: print('! phone connected')
for n, v in tot.items(): print(f'{n:14s} % of time noisy, per boot: {v}' + (f'  bytes lost: {lost[n]}' if lost[n] else ''))
