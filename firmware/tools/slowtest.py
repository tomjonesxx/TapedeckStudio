"""Which sampler steps hold up the audio? Each must stay under 5805 us. usage: slowtest.py hits.wav [rec]
With rec, it all happens during a recording. Without, saving to flash may take ~20 ms: that's expected."""
import subprocess, sys
from bench import *
r = Rig(); bad = 0
def step(n):
    global bad; w = [int(l.split()[2]) for l in r.info() if l.startswith('slowest')][0]; bad += w > 5000; print(f'{w:6d} us  {n}', '<<< TOO SLOW' if w > 5000 else '', flush=True)
step('starting up (ignore)'); bad = 0; rec = len(sys.argv) > 2
if rec: r.send('R', wait=.5); step('recording')
r.send('p', wait=.8); r.send('P'); subprocess.run(['afplay', sys.argv[1]]); step('listening')
r.send('g', 'G', wait=.8); step('tap SAMPLE')
r.send('m903C7F', 'm803C00', wait=.5); step('hear it on a key')
r.send('p', 'P', '>', '>', '<', 'p', 'P', wait=.3); step('trim'); r.send('>', '>', 'p', 'P', wait=.3)
r.send('m90017F', wait=.3); step('assign to a key'); r.send('m800100', wait=2.5); step('saving it')
r.send('g', 'G', wait=.8); step('tap SAMPLE again'); r.send('>', '>', 'p', 'P', 'm997E7F', wait=.3); step('assign to a pad'); time.sleep(2.5); step('saving it')
r.send('g', 'G', wait=.8); r.send('>', '>', 'p', 'P', 'm997E7F', wait=.3); step('replace a pad'); time.sleep(2.5); step('saving it')
r.send('g', wait=1); r.send('G', wait=5.5); step('hold SAMPLE, full 5 s'); r.send('p', wait=.8); r.send('P')
if rec: r.p.reset_input_buffer(); r.send('R', wait=1.2); print(r.p.read(2000).decode(errors='replace').strip().splitlines()[-1])
r.k.write(b'X'); time.sleep(1); step('clear'); print('ALL OK' if not bad else f'{bad} TOO SLOW')
