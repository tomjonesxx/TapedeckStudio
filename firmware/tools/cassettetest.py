"""The recording screen: pictures of it with a fuller and fuller card, how smoothly it turns, and that nothing is lost.
Makes one recording of about 30 s. usage: cassettetest.py outdir"""
import os, re, sys
from bench import *
from screenshot import shot
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); bad = 0
def ok(name, good, note=''):
    global bad; bad += not good; print('ok   ' if good else 'WRONG', name, note, flush=True)
def rate(sec=3):
    r.p.write(b'F'); time.sleep(sec); r.p.reset_input_buffer(); r.p.write(b'F'); return int(re.search(rb'FRAMES (\d+)', r.p.read_until(b'second'))[1])
r.send('p', wait=.8); r.send('P'); shot(r.p, D + '/0_before.png', 1)
r.k.write(b'T'); time.sleep(.3); r.send('R', wait=1.2); shot(r.p, D + '/1_now.png', 2); f = rate(); ok('turns smoothly', f >= 20, f'{f} a second')
for i, w in enumerate(('0', '35', '70', '100')): r.send('u', wait=.5); shot(r.p, D + f'/2_{int(w):03}.png', 2)
f = rate(2); ok('and with a full card', f >= 20, f'{f} a second'); r.send('u')
r.send('>', wait=.4); shot(r.p, D + '/3_selector.png', 1); time.sleep(6.5); shot(r.p, D + '/4_again.png', 1)
r.send('g', wait=.8); r.send('G'); shot(r.p, D + '/5_sampling.png', 1); r.send('g', 'G', wait=1); r.send('p', wait=.9); r.send('P'); shot(r.p, D + '/6_home.png', 1)
r.p.reset_input_buffer(); r.send('R', wait=1.5); log = r.p.read(4000).decode(errors='replace'); stop = [l for l in log.splitlines() if l.startswith('STOP')]
ok('nothing lost', bool(stop) and ' 0 lost' in stop[0], stop[0] if stop else log[-300:]); shot(r.p, D + '/7_after.png', 1)
a = r.ask(); ok('no crash', 'CRASH' not in a, a.replace('\n', ' | ')); print('ALL OK' if not bad else f'{bad} WRONG')
