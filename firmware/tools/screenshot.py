"""Save what the Pico's screen shows. usage: screenshot.py out.png [bench keys to send first, e.g. g]"""
import glob, struct, sys, time, zlib, serial
def shot(p, path, scale=2):
    p.reset_input_buffer(); p.write(b'S'); h = b''
    for _ in range(50):
        h = p.read_until(b'\n')
        if h.startswith(b'SHOT'): break
    w, ht, n = map(int, h.split()[1:]); pal = struct.unpack(f'<{n}H', p.read(n * 2)); d = b''
    t = time.time()
    while len(d) < w * ht and time.time() - t < 5: d += p.read(w * ht - len(d))
    rgb = [bytes(((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31)) * scale for c in pal]
    rows = b''.join((b'\0' + b''.join(rgb[v] for v in d[y * w:(y + 1) * w])) * scale for y in range(ht))
    ch = lambda k, b: struct.pack('>I', len(b)) + k + b + struct.pack('>I', zlib.crc32(k + b))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>2I5B', w * scale, ht * scale, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(rows)) + ch(b'IEND', b''))
if __name__ == '__main__':
    p = serial.Serial(glob.glob('/dev/cu.usbmodem*')[0], 115200, timeout=1, write_timeout=3)
    for k in sys.argv[2:]: p.write(k.encode()); time.sleep(.3)
    shot(p, sys.argv[1])
