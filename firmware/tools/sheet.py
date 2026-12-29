import sys, glob
from PIL import Image
def sheet(files, out, cols=3):
    im = [Image.open(f).resize((480, 360), 0) for f in files]; rows = -(-len(im) // cols)
    o = Image.new('RGB', (cols * 490, rows * 370), (110, 110, 110))
    for i, x in enumerate(im): o.paste(x, (i % cols * 490, i // cols * 370))
    o.save(out)
