# Writes a stereo DSD test file, made with a fifth-order sigma-delta modulator.
# usage: dsd.py OUT.dsf|OUT.dff RATE SECONDS [HZ]
# The left channel is a sine of HZ (997) at 0.4 of full scale, the right one a sine of three times HZ at 0.25.
import math, struct, sys
out, rate, secs = sys.argv[1], int(sys.argv[2]), float(sys.argv[3]); hz = float(sys.argv[4]) if len(sys.argv) > 4 else 997.0
n = int(rate * secs) // 32768 * 32768
def bits(f, a):
    s = [0.0] * 5; r = bytearray(n // 8); w = 2 * math.pi * f / rate
    c = (0.5745, 0.1558, 0.0238, 0.00192, 0.0000805)
    for i in range(n):
        q = 1.0 if sum(k * v for k, v in zip(c, s)) >= 0 else -1.0
        if q > 0: r[i >> 3] |= 128 >> (i & 7)
        s[0] += a * math.sin(w * (i + 0.5)) - q; s[1] += s[0]; s[2] += s[1]; s[3] += s[2]; s[4] += s[3]
    return bytes(r)
ch = [bits(hz, 0.4), bits(hz * 3, 0.25)]
if out.endswith('.dff'):
    data = bytes(x for p in zip(*ch) for x in p)
    def chunk(i, d): return i + struct.pack('>Q', len(d)) + d + b'\0' * (len(d) & 1)
    prop = chunk(b'PROP', b'SND ' + chunk(b'FS  ', struct.pack('>I', rate)) + chunk(b'CHNL', struct.pack('>H', 2) + b'SLFTSRGT') + chunk(b'CMPR', b'DSD \x0enot compressed\0'))
    body = b'DSD ' + chunk(b'FVER', b'\1\5\0\0') + prop + chunk(b'DSD ', data)
    open(out, 'wb').write(b'FRM8' + struct.pack('>Q', len(body)) + body)
else:
    rev = bytes(int(f'{i:08b}'[::-1], 2) for i in range(256)); ch = [c.translate(rev) for c in ch]
    data = b''.join(c[i:i + 4096] for i in range(0, n // 8, 4096) for c in ch)
    open(out, 'wb').write(b'DSD ' + struct.pack('<QQQ', 28, 92 + len(data), 0) + b'fmt ' + struct.pack('<QIIIIIIQII', 52, 1, 0, 2, 2, rate, 1, n, 4096, 0) + b'data' + struct.pack('<Q', 12 + len(data)) + data)
