"""Walks the menus: nothing wraps, Back is always last, pages, scrubbing, 2x. usage: navtest.py outdir"""
import os, re, sys
from bench import *
from screenshot import shot
from sheet import sheet
D = sys.argv[1]; os.makedirs(D, exist_ok=True); r = Rig(); fs = []; bad = 0
def snap(n): f = f'{D}/n{len(fs)}_{n}.png'; shot(r.p, f, 1); fs.append(f)
def st():
    v = r.ask(); m = re.search(r'VIEW (\d+) sel (\d+) edit (\d).*files (\d+) play (\d) (\d+)/(\d+) ms .*page (\d+) blips (\d+) fast (\d)', v)
    return dict(zip('view sel edit files play at len page blips fast'.split(), map(int, m.groups())))
def check(w, ok, more=''):
    global bad; bad += not ok; print(('ok    ' if ok else 'WRONG ') + w, more if not ok else '', flush=True)
click = ('p', 'P')
r.send('p', wait=.8); r.send('P')
r.send('>', '>', '>'); check('home stops at the bottom', st()['sel'] == 2); r.send('<', '<', '<'); check('home stops at the top', st()['sel'] == 1)
r.send(*click)
for _ in range(20):
    time.sleep(.4); s = st()
    if s['files']: break
time.sleep(1); s = st(); check('list opens on the newest', s['sel'] == 0 and s['page'] == 0, s); snap('list')
r.send(*'<<<'); check('stops at the first row', st()['sel'] == 0)
r.send(*'>>>>>>>>>>'); check('stops at Back', st()['sel'] == 6, st()); snap('back')
r.send('<', *click); s = st(); check('Next page', s['page'] == 1 and s['sel'] == 6, s); snap('page2')
r.send(*click, *click); s = st(); check('Next again, twice', s['page'] == 3, s)
r.send('<', *click); s = st(); check('Prev page', s['page'] == 2 and s['sel'] == 5, s)
last = -(-s['files'] // 5) - 1; r.send('>')
for _ in range(last - 2): r.send(*click, wait=0)
time.sleep(.4); s = st(); check('last page has no Next', s['page'] == last, s); snap('lastpage')
r.send('p', wait=.8); r.send('P', '<', *click, wait=4)
# play the longest recent one on the first pages
pages = 0; r.send(*'>>', *click, wait=1.5); a = st(); check('playing, on Pause', a['view'] == 2 and a['play'] and a['sel'] == 1, a); snap('playing')
r.send('>', *click); t = time.time(); a = st(); time.sleep(1.5); b = st(); el = time.time() - t - .3
rate = (b['at'] - a['at']) / 1000 / el; check('2x runs at double speed', b['fast'] and (1.8 < rate < 2.25 or not b['play']), (rate, b)); print('      rate %.2f' % rate); snap('fast')
r.send(*click); r.send(*'<<<<'); check('stops at the waveform', st()['sel'] == 0)
r.send(*click); a = st(); r.send(*'>>>>', wait=.4); b = st(); check('scrubs forward', b['at'] > a['at'] + 100 and b['edit'], (a, b)); snap('scrub')
r.send(*('<' * 60), wait=.4); s = st(); check('scrubs to the start', s['at'] < 2500, s)
r.send(*click); check('lets go', not st()['edit']); r.send(*'>>>>>>'); check('stops at Back', st()['sel'] == 3); snap('playerback')
r.send(*click); s = st(); check('back to the same row', s['view'] == 1 and s['sel'] == 2 and s['page'] == 0, s)
r.send(*'>>>>>>>', *click); check('back home', st()['view'] == 0); r.send('>', *click); snap('slots'); r.send(*click); s = st(); check('empty list: only Back', s['view'] == 0, s)
print('ignored blips so far', s['blips']); sheet(fs, D + '/sheet.png', 4); print('ALL OK' if not bad else f'{bad} WRONG')
