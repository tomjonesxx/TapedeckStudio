"""Restarts the Pico again and again and reports any crash. usage: boottest.py times"""
import glob, serial, sys, time
def port():
    for _ in range(80):
        for g in glob.glob('/dev/cu.usbmodem*'):
            try: return serial.Serial(g, 115200, timeout=.3, write_timeout=3)
            except Exception: pass
        time.sleep(.25)
    sys.exit('no Pico')
p = port(); p.write(b'i'); time.sleep(.3); p.read(999); n = crashes = 0
for n in range(1, int(sys.argv[1]) + 1):
    p.write(b'Z'); t = time.time(); p.close(); time.sleep(1.2); p = port()
    log = b''
    while time.time() - t < 12.5:
        try: log += p.read(4000)
        except Exception: p.close(); time.sleep(1); p = port()
    p.reset_input_buffer(); p.write(b'?'); time.sleep(.4); r = p.read(3000).decode(errors='replace')
    if 'LAST CRASH' in r: crashes += 1; print(n, [l for l in r.splitlines() if 'CRASH' in l][0], '| log:', log.decode(errors='replace')[-300:].replace('\n', ' / '), flush=True); p.write(b'i'); time.sleep(.3)
    elif 'card=1' not in r: print(n, 'no card?', r[-200:], flush=True)
print(f'{n} restarts, {crashes} crashes')
