"""Bench audio tests for the TapeDeck Audio Kit: capture over USB serial and measure.

Needs the esp32-bench firmware (serial at 921600, 'd<N>' dumps N seconds of audio).

usage: audiotest.py <label> [tone_hz|silence] [seconds] [pre-commands]
  pre-commands are sent to the Audio Kit before capturing, e.g. 'i' (next input),
  'b' (Bluetooth advertising off/on), 'w0309' (write codec register 03 = 09).
Captures and generated tones go to $AUDIOTEST_OUT (default: ./captures).
"""
import cmath, math, os, struct, subprocess, sys, time, wave
import serial

PORT = os.environ.get('AUDIOKIT_PORT', '/dev/cu.usbserial-0001')
SR = 44100
OUT = os.environ.get('AUDIOTEST_OUT', os.path.join(os.getcwd(), 'captures'))


def fft(x):
    n = len(x)
    a = list(x)
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j |= bit
        if i < j:
            a[i], a[j] = a[j], a[i]
    size = 2
    while size <= n:
        w = cmath.exp(-2j * math.pi / size)
        half = size // 2
        tw = [w ** k for k in range(half)]
        for start in range(0, n, size):
            for k in range(half):
                u = a[start + k]
                v = a[start + k + half] * tw[k]
                a[start + k] = u + v
                a[start + k + half] = u - v
        size *= 2
    return a


def make_tone(hz, secs, dbfs=-6.0):
    path = os.path.join(OUT, f'tone_{hz}.wav')
    if os.path.exists(path):
        return path
    amp = 32767 * 10 ** (dbfs / 20)
    w = wave.open(path, 'wb')
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    fr = bytearray()
    for i in range(int(SR * secs)):
        v = int(amp * math.sin(2 * math.pi * hz * i / SR))
        fr += struct.pack('<hh', v, v)
    w.writeframes(fr); w.close()
    return path


def capture(secs, pre=b''):
    s = serial.Serial(PORT, 921600, timeout=0.5)
    s.dtr = False; s.rts = False
    time.sleep(float(os.environ.get('BOOT_WAIT', 4)))  # opening the port resets the board
    boot = s.read(1_000_000)
    print('phone:', 'connected' if b'phone connected' in boot and b'phone disconnected' not in boot.split(b'phone connected')[-1] else 'not connected')
    if pre:
        s.write(pre); time.sleep(1.5); s.read(1_000_000)
    s.write(b'd' + str(secs).encode())
    buf = b''
    t0 = time.time()
    while b'DUMP ' not in buf and time.time() - t0 < secs + 10:
        buf += s.read(4096)
    if b'DUMP ' not in buf:
        raise SystemExit('no DUMP from the Audio Kit: ' + buf[-200:].decode(errors='replace'))
    i = buf.index(b'DUMP ')
    j = buf.index(b'\n', i)
    n = int(buf[i + 5:j])
    data = buf[j + 1:]
    t0 = time.time()
    while len(data) < n and time.time() - t0 < 30:
        data += s.read(n - len(data))
    if len(data) < n:
        raise SystemExit(f'capture short: {len(data)} of {n} bytes')
    return data[:n]


def stats(data, label, tone=None):
    v = struct.unpack('<%dh' % (len(data) // 2), data)
    L = v[0::2]; R = v[1::2]
    w = wave.open(os.path.join(OUT, f'cap_{label}.wav'), 'wb')
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(data); w.close()
    print(f'== {label}: {len(L)/SR:.1f} s')
    for name, ch in (('L', L), ('R', R)):
        mean = sum(ch) / len(ch)
        x = [s - mean for s in ch]
        rms = math.sqrt(sum(s * s for s in x) / len(x)) or 1e-9
        peak = max(abs(s) for s in x)
        d = [abs(x[i + 1] - x[i]) for i in range(len(x) - 1)]
        drms = math.sqrt(sum(e * e for e in d) / len(d)) or 1e-9
        clicks = sum(1 for e in d if e > 8 * drms and e > 200)
        line = (f'  {name}: rms {20*math.log10(rms/32768):6.1f} dBFS  '
                f'peak {20*math.log10(max(peak,1)/32768):6.1f}  DC {mean:7.1f}  clicks {clicks}')
        N = 32768
        seg = x[len(x) // 2 - N // 2: len(x) // 2 + N // 2]
        win = [seg[i] * (0.5 - 0.5 * math.cos(2 * math.pi * i / (N - 1))) for i in range(N)]
        mag = [abs(c) for c in fft(win)[:N // 2]]
        ref = 32768 * N / 4  # full-scale sine with a Hann window
        if tone:
            k0 = round(tone * N / SR)
            fund = sum(mag[k] ** 2 for k in range(k0 - 4, k0 + 5))
            rest = sum(mag[k] ** 2 for k in range(20, N // 2) if abs(k - k0) > 4)
            line += f'  tone {10*math.log10(fund)-20*math.log10(ref):6.1f} dBFS  THD+N {10*math.log10(rest/fund):6.1f} dB'
        peaks = []
        for k in range(3, N // 2 - 1):
            if tone and abs(k - round(tone * N / SR)) <= 4:
                continue
            if mag[k] > mag[k - 1] and mag[k] >= mag[k + 1]:
                peaks.append((mag[k], k))
        peaks.sort(reverse=True)
        line += '\n     top lines: ' + ', '.join(f'{k*SR/N:.0f} Hz {20*math.log10(m/ref):.0f} dB' for m, k in peaks[:6])
        print(line)


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    label = sys.argv[1]
    mode = sys.argv[2] if len(sys.argv) > 2 else 'silence'
    secs = int(sys.argv[3]) if len(sys.argv) > 3 else 2
    pre = sys.argv[4].encode() if len(sys.argv) > 4 else b''
    player = None
    tone = None
    if mode != 'silence':
        tone = int(mode)
        player = subprocess.Popen(['afplay', make_tone(tone, secs + 15)])
        time.sleep(1.0)
    try:
        data = capture(secs, pre)
    finally:
        if player:
            player.terminate()
    stats(data, label, tone)
