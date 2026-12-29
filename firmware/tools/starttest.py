"""Restarts the Audio Kit again and again and checks the input is clean each time (quiet LINEIN needed). usage: starttest.py [seconds]"""
import re, serial, sys, time
k = serial.Serial(); k.port = '/dev/cu.usbserial-0001'; k.baudrate = 921600; k.timeout = .1; k.dtr = False; k.rts = False; k.open()
end = time.time() + float(sys.argv[1] if len(sys.argv) > 1 else 60); out = []; notes = []
while time.time() < end:
    k.rts = True; time.sleep(.1); k.reset_input_buffer(); k.rts = False; t = time.time(); b = b''; first = None
    while time.time() - t < 8:
        b += k.read(4000); l = re.findall(rb'L +(-?[\d.]+) dB +R +(-?[\d.]+) dB', b)
        if l and first is None: first = time.time() - t
        if len(l) >= 4: break
    lv = [(float(a), float(c)) for a, c in l[1:]]; out.append(max((max(p) for p in lv), default=None)); notes += re.findall(rb'INPUT[^\n]*', b)
    if out[-1] is None or out[-1] > -40: print('BAD', len(out), lv, flush=True)
bad = sum(v is None or v > -40 for v in out); print(f'{len(out)} starts, {bad} bad, first level after {first} s, loudest {out}'); [print(n.decode(errors='replace')) for n in notes]
