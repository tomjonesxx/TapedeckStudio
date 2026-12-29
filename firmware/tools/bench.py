"""Helpers for the test scripts: talk to both boards over USB."""
import glob, serial, time
class Rig:
    def __init__(s):
        s.p = serial.Serial(glob.glob('/dev/cu.usbmodem*')[0], 115200, timeout=.3, write_timeout=3)
        k = serial.Serial(); k.port = '/dev/cu.usbserial-0001'; k.baudrate = 921600; k.timeout = .1; k.dtr = False; k.rts = False; k.open(); s.k = k
        time.sleep(4.5); s.p.reset_input_buffer(); k.reset_input_buffer()   # opening the port restarts the Audio Kit
    def kit(s, *want): return [l for l in s.k.read(90000).decode(errors='replace').splitlines() if l.startswith(want or ('SAMPLER', '  key', '  pad', 'slowest', 'link from', 'Guru', 'Backtrace'))]
    def send(s, *c, wait=.3):
        for x in c: s.p.write(x if isinstance(x, bytes) else x.encode()); time.sleep(.09)
        time.sleep(wait)
    def ask(s): s.p.reset_input_buffer(); s.p.write(b'?'); time.sleep(.3); return s.p.read(3000).decode(errors='replace').strip()
    def info(s): s.k.reset_input_buffer(); s.k.write(b'v'); time.sleep(.4); return s.kit()
