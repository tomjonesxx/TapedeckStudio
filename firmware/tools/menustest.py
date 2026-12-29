"""Lists and the player while recording and when full of news, and how smooth the player is. Makes one recording. usage: menustest.py outdir"""
import os, re, sys
from bench import *
from screenshot import shot
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); bad = 0; click = 'pP'
def ok(name, good, note=''):
    global bad; bad += not good; print('ok   ' if good else 'WRONG', name, note, flush=True)
def snap(n): shot(r.p, f'{D}/{n}.png', 1)
def view(): return re.search(r'VIEW (\d+)', r.ask())[1]
def home(): r.send('p', wait=.8); r.send('P')
home(); r.send('R', wait=1.5); r.send('<', *click, wait=3); ok('recordings open while recording', view() == '1'); snap('list_recording')
r.send(*'>>>>>', *click, wait=1.5); snap('page2'); home(); r.send('>', *click); snap('slots_recording'); home()
r.p.reset_input_buffer(); r.send('R', wait=1.5); stop = [l for l in r.p.read(5000).decode(errors='replace').splitlines() if l.startswith('STOP')]; ok('nothing lost', bool(stop) and ' 0 lost' in stop[0], stop)
r.send('<', *click, wait=.4); snap('news'); time.sleep(2.5); r.send(*click, wait=1); ok('player opens', view() == '2')
r.p.write(b'F'); time.sleep(3); r.p.reset_input_buffer(); r.p.write(b'F'); f = int(re.search(rb'FRAMES (\d+)', r.p.read_until(b'second'))[1]); ok('player is smooth', f >= 12, f'{f} a second')
r.send('>', *click); snap('fast'); r.send('>'); snap('player_back'); r.send(*click); ok('back goes to the list', view() == '1'); home(); ok('hold goes home', view() == '0')
a = r.ask(); ok('no crash', 'CRASH' not in a, a.replace('\n', ' | ')); print('ALL OK' if not bad else f'{bad} WRONG')
