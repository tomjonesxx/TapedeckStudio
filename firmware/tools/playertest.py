"""Everything the player does while it's playing: pause, carry on, scrub, 2x, 2x with scrubbing. Any of them crashing shows here.
Makes one 20 s recording. usage: playertest.py"""
import re
from bench import *
r = Rig(); bad = 0; c = ('p', 'P'); r.send('i')
def ok(n, g, note=''):
    global bad; bad += not g; print('ok   ' if g else 'WRONG', n, note, flush=True)
def st(): return tuple(map(int, re.search(r'play (\d) (\d+)/(\d+) ms .*fast (\d)', r.ask()).groups()))
def speed(): a = st(); t = time.time(); time.sleep(1.5); b = st(); return round((b[1] - a[1]) / 1000 / (time.time() - t), 2)
r.send('R', wait=20); r.send('R', wait=2.5); r.send('p', wait=.8); r.send('P', '<', *c, wait=4); r.send(*c, wait=.5); ok('plays', .85 < speed() < 1.15 and st()[2] >= 10000, st())
r.send(*c); a = st(); ok('pauses', not a[0] and st()[1] == a[1], a); r.send(*c); ok('carries on', .85 < speed() < 1.15 and st()[1] > a[1], st())
def rewind():   # from Play/Pause, playing or not, to playing from the start
    if st()[0]: r.send(*c)
    r.send('<', *c, *'<' * 50, *c, '>', *c, wait=.2)
def scrub(name, limit): a = st(); r.send('<', *c, *'>' * 8, wait=.2); b = st(); ok(name, b[0] and limit < b[1] - a[1], (a[1], b[1])); r.send(*c, '>')
rewind(); a = st(); ok('rewinds', a[0] and a[1] < 1500, a); scrub('scrubs while playing', 1500)
rewind(); r.send('>', *c); v = speed(); ok('2x', 1.7 < v < 2.3 and st()[3], v); r.send('<'); rewind(); r.send(*c); a = st(); r.send(*c); ok('pauses and carries on at 2x', not a[0] and st()[0] and st()[3], a)
rewind(); scrub('scrubs at 2x', 2500); r.send('>', *c, '<'); rewind(); v = speed(); ok('back to normal', .85 < v < 1.15 and not st()[3], v)
time.sleep(1); r.send('p', wait=.8); r.send('P'); ok('no crash', 'CRASH' not in r.ask()); print('ALL OK' if not bad else f'{bad} WRONG')
