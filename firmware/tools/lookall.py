"""A picture of every screen, as the case shows it. Leaves samples alone; makes one 3 s recording. usage: lookall.py outdir"""
import os, re, sys
from bench import *
from screenshot import shot
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig()
def view(): return int(re.search(r'VIEW (\d+)', r.ask())[1])
def snap(n, want): v = view(); print('ok   ' if v == want else 'WRONG', n, v, flush=True); shot(r.p, f'{D}/{n}.png', 1)
def home(): r.send('p', wait=.8); r.send('P')
click = 'pP'
home(); snap('home', 0); r.send('<'); snap('home_top', 0); r.send('>'); snap('home_bottom', 0)
r.k.write(b'T'); time.sleep(1.5); r.send('R', wait=2.5); snap('recording', 0); r.send('R', wait=5)
r.send('<', *click, wait=3); snap('recordings', 1); r.send(*'>>>>>>>'); snap('recordings_back', 1); r.send(*'<<<<<<<<', *click, wait=.6); snap('player', 2)
r.send('<', *click); snap('player_scrub', 2); home()
r.send('>', *click); snap('slots', 7)
if 'slots 0' not in r.ask():
    r.send(*'<<<<<<', *click); snap('slot', 8); r.send('>', *click); snap('move', 9)
home(); r.send('g', wait=.9); r.send('G'); r.k.write(b'T'); snap('sampling', 3); time.sleep(5.2); snap('trim', 4)
r.send('<', *click); snap('trim_edit', 4); home()
r.send('Y'); snap('selector_test', 10); r.send('Y'); snap('selector_test1', 10); r.send(*'YYYY'); snap('selector_results', 10); r.send('Y'); home()
print(r.ask())
