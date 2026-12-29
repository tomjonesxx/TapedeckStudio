import sys,re; sys.path.insert(0,'.')
from bench import *
r=Rig()
def rec(name,steps):
    r.p.reset_input_buffer(); r.send('R',wait=2); r.send('F',wait=4)
    r.p.reset_input_buffer(); r.send('F'); f=r.p.read(400).decode(errors='replace').split()
    for k,w in steps: r.send(k,wait=w)
    r.p.reset_input_buffer(); r.send('R',wait=1.5); l=[x for x in r.p.read(3000).decode(errors='replace').splitlines() if x.startswith('STOP')]
    print(name,' '.join(f[:6]),l,flush=True)
time.sleep(12)
rec('cassette only',[]); rec('stalls and damaged packets',[('W',2),('Q',1.5),('W',2),('Q',1.5)])
rec('usual screen',[('>',5)])
