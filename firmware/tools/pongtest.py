"""Plays the Easter egg with made-up MPK messages. usage: pongtest.py outdir"""
import os, re, sys, time
from bench import *
from screenshot import shot
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); bad = 0
def ok(name, good, note=''):
    global bad; bad += not good; print('ok   ' if good else 'WRONG', name, note, flush=True)
def midi(*b): r.p.write(b'm' + bytes(b).hex().encode()); time.sleep(.03)
def key(n): midi(0x90, n, 90); midi(0x80, n, 0)
def pad(): midi(0x99, 36, 90); midi(0x89, 36, 0)
def tune(root=60):
    for s in (0, -5, -5, -3, -5, -1, 0): key(root + s); time.sleep(.12)
    time.sleep(.3)
def view(): return int(re.search(r'VIEW (\d+)', r.ask())[1])
def quick():
    r.p.reset_input_buffer(); r.p.write(b'?'); t = r.p.read_until(b'STATE').decode(errors='replace')
    m = re.search(r'stage (\d) joined (\d)(\d) score (\d+)-(\d+) hits (\d+) ball (-?\d+),(-?\d+) going (\w+) paddles (\d+) (\d+) speed (\d+)', t)
    f = re.search(r'FRAMES (\d+)', t); return ([int(x) if x.lstrip('-').isdigit() else x for x in m.groups()] if m else None), int(f[1]) if f else 0
r.send('i'); key(60); key(62); key(64); ok('ordinary playing does nothing', view() == 0)
time.sleep(2.1); tune(); ok('the tune starts it', view() == 11)
midi(0xB0, 1, 60); ok('the joystick is not a player', quick()[0][1] == 0)
midi(0xB0, 70, 0); a = quick()[0]; midi(0xB0, 70, 127); b = quick()[0]
ok('first knob is the left paddle', a[1] == 1 and a[9] == 114 and b[9] == 0, f'{a[9]} to {b[9]}'); shot(r.p, D + '/waiting.png')
pad(); quick(); time.sleep(2); fps = quick()[1]; ok('smooth', fps >= 28, f'{fps} frames a second'); t = time.time(); most = 0
while time.time() - t < 45:      # follow the ball for a while, then let it win
    s, f = quick(); time.sleep(.01)
    if not s: break
    most = max(most, s[5])
    if time.time() - t < 14 and s[8] == 'left': midi(0xB0, 70, 127 - max(0, min(127, int((s[7] - 12) * 127 / 114))))
    elif time.time() - t > 14: midi(0xB0, 70, 127 if s[7] > 69 else 0)
    if s[5] == 3 and not os.path.exists(D + '/play.png'): shot(r.p, D + '/play.png')
    if s[0] == 3: break
ok('the ball is hit back and forth', most >= 4, f'{most} hits, score {s[3]}-{s[4]}')
ok('first to 11 ends it', s[0] == 3 and max(s[3:5]) == 11, s)
if s[0] == 3: shot(r.p, D + '/over.png'); time.sleep(1.1); pad(); ok('play again', quick()[0][0] == 0)
midi(0xB0, 71, 127); a = quick()[0]; ok('second knob is the right paddle', a[2] == 1 and a[10] == 0, a); shot(r.p, D + '/two.png')
midi(0xB0, 72, 64); pad(); time.sleep(2); a = quick()[0]; ok('the Pico leaves it alone then', a[10] == 0 and a[9] != 63, a)
r.send('p', wait=1.5); r.send('P'); ok('holding the selector leaves', view() == 0)
time.sleep(2.1); tune(48); ok('works in another key', view() == 11); pad(); time.sleep(1.5)
r.send('R', wait=3); a = r.ask(); ok('RECORD ends it and records', 'VIEW 0' in a and 'rec=1' in a)
time.sleep(1); tune(); ok("won't start while recording", view() == 0); r.p.reset_input_buffer(); r.send('R', wait=1.5)
log = r.p.read(3000).decode(errors='replace'); stop = [l for l in log.splitlines() if l.startswith('STOP')]; ok('nothing lost', bool(stop) and ' 0 lost' in stop[0], stop[0] if stop else log[-200:])
a = r.ask(); ok('no crash', 'CRASH' not in a, re.search(r'STACK.*', a)[0]); print(r.info())
print('ALL OK' if not bad else f'{bad} WRONG')
