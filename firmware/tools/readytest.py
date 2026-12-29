"""The main screen when it isn't recording: every state, and starting and stopping. One short recording. usage: readytest.py outdir"""
import os, re, sys
from bench import *
from screenshot import shot
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); bad = 0; n = 0
def snap(name):
    global n; shot(r.p, f'{D}/{n:02}_{name}.png', 2); n += 1
def ok(name, good, note=''):
    global bad; bad += not good; print('ok   ' if good else 'WRONG', name, note, flush=True)
def still():
    a, b = D + '/a.tmp', D + '/b.tmp'; shot(r.p, a, 1); time.sleep(.5); shot(r.p, b, 1); x, y = open(a, 'rb').read(), open(b, 'rb').read(); os.remove(a); os.remove(b); return x == y
def view(): return re.search(r'VIEW (\d+) sel (\d+)', r.ask()).groups()
r.send('p', wait=.8); r.send('P'); time.sleep(12); snap('ready'); ok('nothing moves while it waits', still())
r.send('>', wait=.05); snap('sliding'); time.sleep(.5); snap('samples'); time.sleep(6.5); ok('the choice stays put', view() == ('0', '2')); r.send('<'); snap('recordings'); ok('turning left picks recordings', view() == ('0', '1')); r.send('p', 'P', wait=1.5); ok('click opens the list', view()[0] == '1')
r.send('p', wait=.8); r.send('P', '>', 'p', 'P'); ok('and samples', view()[0] == '7'); r.send('p', wait=.8); r.send('P')
r.send('m997E5A', wait=.2); snap('played')
for w in '0', '35', '70', '100', 'nocard': r.send('u', wait=.3); (w == 'nocard') and snap(w)
r.send('u'); r.k.write(b'T'); time.sleep(.35); snap('sound'); time.sleep(2.5)
r.send('R', wait=1.5); ok('turns while recording', not still()); snap('recording'); r.p.reset_input_buffer(); r.send('R', wait=1.3); log = r.p.read(3000).decode(errors='replace'); stop = [l for l in log.splitlines() if l.startswith('STOP')]
snap('saved'); ok('stops when it stops', still()); ok('nothing lost', bool(stop) and ' 0 lost' in stop[0], stop); time.sleep(3)
r.k.rts = True; time.sleep(1.2); snap('nokit'); r.k.rts = False; time.sleep(4); snap('ready_again'); a = r.ask(); ok('no crash', 'CRASH' not in a, a.replace('\n', ' | ')); print('ALL OK' if not bad else f'{bad} WRONG')
