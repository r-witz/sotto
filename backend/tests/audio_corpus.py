#!/usr/bin/env python3
"""Generates the test audio. Everything is synthetic and seeded: the same command always gives the same files.

usage: audio_corpus.py OUT_DIR [--speed]   (--speed also writes the long files the benchmarks use)
Needs numpy, and the flac, lame, wavpack and ffmpeg commands.
"""
import json, os, struct, subprocess, sys
import numpy as np

out = sys.argv[1]
speed = '--speed' in sys.argv
os.makedirs(out, exist_ok=True)


def music(seconds, rate, channels, seed):
    """Something with the structure of music: chords that decay, a bass, hits of noise, a slow swell. float64 in -1..1."""
    r = np.random.default_rng(seed)
    n = int(seconds * rate)
    t = np.arange(n) / rate
    x = np.zeros((n, channels))
    beat = 0.42
    for b in range(int(seconds / beat) + 1):
        s = int(b * beat * rate)
        if s >= n: break
        m = min(n - s, int(1.6 * rate))
        tt = t[:m]
        root = 110 * 2 ** (r.choice([0, 3, 5, 7, 10]) / 12)
        for k in (1, 1.25, 1.5, 2):
            for h in range(1, 9):
                f = root * k * h
                if f > rate * 0.45: continue
                a = 0.05 / h ** 1.1 * np.exp(-tt * (1.5 + h * 0.7))
                w = np.sin(2 * np.pi * f * tt + r.uniform(0, 6.28)) * a
                pan = r.uniform(0.25, 1, channels)
                x[s:s + m] += w[:, None] * pan
        m2 = min(n - s, int(0.18 * rate))
        hit = r.normal(size=(m2, 1)) * np.exp(-t[:m2, None] * 38) * 0.11
        x[s:s + m2] += hit * r.uniform(0.6, 1, channels)
    x += r.normal(size=x.shape) * 0.0004
    return x * (0.75 + 0.25 * np.sin(2 * np.pi * t / 7.3))[:, None] * 0.8


def to_int(x, bits):
    q = 2.0 ** (bits - 1)
    return np.clip(np.round(x * q), -q, q - 1).astype(np.int64)


def pcm_bytes(v, bits, unsigned8=True):
    v = v.reshape(-1)
    if bits == 8: return (v + 128).astype(np.uint8).tobytes() if unsigned8 else v.astype(np.int8).tobytes()
    if bits == 16: return v.astype('<i2').tobytes()
    if bits == 24: return v.astype('<i4').view(np.uint8).reshape(-1, 4)[:, :3].tobytes()
    return v.astype('<i4').tobytes()


def wav(path, data, rate, channels, bits, tag=1, valid=None):
    block = channels * bits // 8
    if tag == 0xFFFE or channels > 2 or bits > 16:
        sub = 3 if tag == 3 else 1
        guid = struct.pack('<H', sub) + bytes.fromhex('000000001000800000aa00389b71')
        fmt = struct.pack('<HHIIHHHHI', 0xFFFE, channels, rate, rate * block, block, bits, 22, valid or bits, 0) + guid
    else:
        fmt = struct.pack('<HHIIHH', tag, channels, rate, rate * block, block, bits)
    pad = b'\0' * (len(data) & 1)
    body = b'WAVE' + b'fmt ' + struct.pack('<I', len(fmt)) + fmt + b'data' + struct.pack('<I', len(data)) + data + pad
    with open(path, 'wb') as f: f.write(b'RIFF' + struct.pack('<I', len(body)) + body)


def run(*a): subprocess.run(a, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def p(name): return os.path.join(out, name)


man = []
def add(name, **k): man.append(dict(file=name, **k))


def flac(src, dst, *opts): run('flac', '-s', '-f', '--no-padding', *opts, '-o', p(dst), p(src))


# depths, sample rates and channels
i = 0
for rate in (8000, 11025, 22050, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000):
    for bits in (16, 24, 32):
        ch = (1, 2, 2, 6, 2, 8, 2, 3, 2, 4, 5)[i % 11]
        sec = 0.6 if rate > 100000 else 1.1
        w = 'c_%d_%d_%d' % (rate, bits, ch)
        wav(p(w + '.wav'), pcm_bytes(to_int(music(sec, rate, ch, 1000 + i), bits), bits), rate, ch, bits)
        add(w + '.wav', kind='wav')
        lax = ['--lax'] if rate > 65535 or bits == 32 else []
        flac(w + '.wav', w + '.flac', '-%d' % (i % 9), *lax)
        add(w + '.flac', kind='flac', pcm=w + '.wav')
        i += 1
# other small depths
for bits, pad in ((8, 8), (12, 16), (20, 24)):
    v = to_int(music(1, 44100, 2, 50 + bits), bits)
    name = 'd_%d' % bits
    wav(p(name + '.wav'), pcm_bytes(v << (pad - bits), pad), 44100, 2, pad, 0xFFFE if pad != bits else 1, bits)
    add(name + '.wav', kind='wav')
    flac(name + '.wav', name + '.flac'); add(name + '.flac', kind='flac', pcm=name + '.wav')
# block sizes and encoder settings
base = to_int(music(2, 44100, 2, 7), 16)
wav(p('b.wav'), pcm_bytes(base, 16), 44100, 2, 16); add('b.wav', kind='wav')
for bs in (16, 17, 192, 576, 1000, 4096, 4608, 8192, 16384, 32768, 65535):
    flac('b.wav', 'b_bs%d.flac' % bs, '-b', str(bs), '--lax'); add('b_bs%d.flac' % bs, kind='flac', pcm='b.wav')
for lv in range(9):
    flac('b.wav', 'b_l%d.flac' % lv, '-%d' % lv); add('b_l%d.flac' % lv, kind='flac', pcm='b.wav')
flac('b.wav', 'b_l32.flac', '-l', '32', '--lax', '-r', '0,15', '-e', '-p'); add('b_l32.flac', kind='flac', pcm='b.wav')
flac('b.wav', 'b_nomd5.flac', '--no-md5-sum'); add('b_nomd5.flac', kind='flac', pcm='b.wav')
# full-scale noise (verbatim and escape paths), silence (constant), wasted bits, square wave at full scale
r = np.random.default_rng(3)
for bits in (16, 24, 32):
    lo, hi = -2 ** (bits - 1), 2 ** (bits - 1)
    sig = {'noise': r.integers(lo, hi, (30000, 2)), 'zero': np.zeros((30000, 2), np.int64),
           'wasted': (r.integers(lo >> 5, hi >> 5, (30000, 2)) // 8) << 5,
           'square': np.where((np.arange(30000) // 50 % 2)[:, None] == 0, lo, hi - 1) * np.ones((1, 2), np.int64),
           'burst': np.where(r.random((30000, 2)) < 0.001, r.integers(lo, hi, (30000, 2)), r.integers(-4, 5, (30000, 2)))}
    for k, v in sig.items():
        n = 's_%s_%d' % (k, bits)
        wav(p(n + '.wav'), pcm_bytes(v, bits), 48000, 2, bits); add(n + '.wav', kind='wav')
        flac(n + '.wav', n + '.flac', '-8'); add(n + '.flac', kind='flac', pcm=n + '.wav')
# tiny and empty
for n in (0, 1, 2, 15, 16, 17, 100, 4095, 4096, 4097):
    v = to_int(music(0.2, 44100, 2, 9)[:n], 16)
    name = 't_%d' % n
    wav(p(name + '.wav'), pcm_bytes(v, 16), 44100, 2, 16); add(name + '.wav', kind='wav')
    if n: flac(name + '.wav', name + '.flac', '--lax')
    else:  # the flac tool refuses an empty file, so this is a stream with a header and no frame
        info = struct.pack('>HH', 4096, 4096) + b'\0' * 6 + ((44100 << 44) | (1 << 41) | (15 << 36)).to_bytes(8, 'big') + bytes.fromhex('d41d8cd98f00b204e9800998ecf8427e')
        open(p(name + '.flac'), 'wb').write(b'fLaC\x80\0\0\x22' + info)
    add(name + '.flac', kind='flac', pcm=name + '.wav')
# the FLAC encoder of FFmpeg makes streams that the flac tool does not
for q in (0, 5, 12):
    run('ffmpeg', '-y', '-i', p('b.wav'), '-c:a', 'flac', '-compression_level', str(q), p('f_%d.flac' % q))
    add('f_%d.flac' % q, kind='flac', pcm='b.wav')
run('ffmpeg', '-y', '-i', p('b.wav'), '-c:a', 'flac', '-lpc_type', 'cholesky', '-lpc_passes', '4', '-ch_mode', 'mid_side', p('f_ms.flac'))
add('f_ms.flac', kind='flac', pcm='b.wav')
# gapless: one signal, cut at an odd place
g = to_int(music(3, 44100, 2, 77), 16)
cut = 66151
for n, v in (('g_all', g), ('g_a', g[:cut]), ('g_b', g[cut:])):
    wav(p(n + '.wav'), pcm_bytes(v, 16), 44100, 2, 16); add(n + '.wav', kind='wav')
    flac(n + '.wav', n + '.flac'); add(n + '.flac', kind='flac', pcm=n + '.wav')
    run('lame', '--quiet', '-V2', p(n + '.wav'), p(n + '.mp3')); add(n + '.mp3', kind='mp3', pcm=n + '.wav')
# float WAV, RF64, W64-less variants, AIFF
fl = music(1, 48000, 2, 21)
wav(p('w_f32.wav'), fl.astype('<f4').tobytes(), 48000, 2, 32, 3); add('w_f32.wav', kind='wav')
wav(p('w_f64.wav'), fl.astype('<f8').tobytes(), 48000, 2, 64, 3); add('w_f64.wav', kind='wav')
run('ffmpeg', '-y', '-i', p('b.wav'), '-rf64', 'always', p('w_rf64.wav')); add('w_rf64.wav', kind='wav')
for c, n in (('pcm_s8', 'a_s8.aiff'), ('pcm_s16be', 'a_s16.aiff'), ('pcm_s24be', 'a_s24.aiff'), ('pcm_s32be', 'a_s32.aiff'),
             ('pcm_s16le', 'a_sowt.aifc'), ('pcm_f32be', 'a_f32.aifc'), ('pcm_f64be', 'a_f64.aifc')):
    run('ffmpeg', '-y', '-i', p('w_f64.wav'), '-c:a', c, '-f', 'aiff', p(n)); add(n, kind='aiff')
# MP3: every rate family, mono, joint stereo, constant and variable rate, intensity-free lame output and ffmpeg's
for k, (rate, ch, opts) in enumerate((
    (44100, 2, ['-b', '320']), (44100, 2, ['-b', '128', '-m', 'j']), (44100, 2, ['-V0']), (44100, 2, ['-V9']), (48000, 2, ['-b', '192']),
    (32000, 2, ['-b', '96']), (44100, 1, ['-b', '64', '-m', 'm']), (22050, 2, ['-b', '64']), (24000, 1, ['-b', '48', '-m', 'm']),
    (16000, 2, ['-b', '32']), (11025, 1, ['-b', '16', '-m', 'm']), (8000, 1, ['-b', '8', '-m', 'm']), (44100, 2, ['-b', '192', '-m', 's']),
    (44100, 2, ['--freeformat', '-b', '400']), (44100, 2, ['-b', '160', '-p']))):
    n = 'm_%02d' % k
    wav(p(n + '.wav'), pcm_bytes(to_int(music(2.3, rate, ch, 300 + k), 16), 16), rate, ch, 16)
    run('lame', '--quiet', '--resample', str(rate / 1000), *opts, p(n + '.wav'), p(n + '.mp3'))
    add(n + '.mp3', kind='mp3', pcm=n + '.wav', reference='none' if '--freeformat' in opts else 'ffmpeg')  # FFmpeg cannot read free format
run('lame', '--quiet', '-t', '-b', '128', p('b.wav'), p('m_notag.mp3')); add('m_notag.mp3', kind='mp3', pcm='b.wav')
# ALAC and WavPack, both exact
for k, (src, bits) in enumerate((('b', 16), ('c_96000_24_2', 24), ('c_44100_16_4', 16), ('c_11025_16_6', 16), ('s_noise_16', 16), ('s_noise_24', 24), ('s_square_16', 16),
                                 ('s_burst_24', 24), ('s_zero_16', 16), ('s_wasted_24', 24), ('t_1', 16), ('t_4097', 16), ('t_100', 16), ('c_8000_16_1', 16), ('c_192000_24_6', 24))):
    n = 'l_%02d.m4a' % k
    try: run('ffmpeg', '-y', '-i', p(src + '.wav'), '-c:a', 'alac', '-sample_fmt', 's16p' if bits == 16 else 's32p', '-compression_level', str(k % 3), p(n))
    except subprocess.CalledProcessError: continue  # the encoder of FFmpeg refuses this layout
    add(n, kind='alac', pcm=src + '.wav')
for k, src in enumerate(('b', 'c_96000_24_2', 'c_44100_32_1', 'c_11025_16_6', 's_noise_16', 's_noise_24', 's_noise_32', 's_burst_24', 's_zero_16', 's_wasted_24', 'd_8', 'd_12', 'd_20',
                         't_1', 't_4097', 'w_f32', 'c_8000_16_1', 'c_192000_24_6', 'c_352800_16_8')):
    n = 'k_%02d.wv' % k
    run('wavpack', '-q', '-y', *(('-f',), (), ('-h',), ('-hh', '-x3'))[k % 4], p(src + '.wav'), '-o', p(n)); add(n, kind='wavpack', pcm=src + '.wav')
run('wavpack', '-q', '-y', '-b256', p('b.wav'), '-o', p('k_hybrid.wv')); add('k_hybrid.wv', kind='wavpack', lossless='0')
run('ffmpeg', '-y', '-i', p('b.wav'), '-c:a', 'alac', '-movflags', '+faststart', p('l_fast.m4a')); add('l_fast.m4a', kind='alac', pcm='b.wav')
# ALAC has no checksum, so a sudden loud part may be damage. Here it is a drum at full scale after near silence,
# then the same again with a tone that stays.
t = np.arange(6 * 44100) / 44100
drum = lambda at: np.where(t < at, 0, 0.99 * np.cos(2 * np.pi * 110 * (t - at)) * np.exp(-9 * np.maximum(t - at, 0)))
v = np.random.default_rng(5).normal(size=len(t)) * 0.0003 + drum(0.7) + drum(2.503) + np.where(t < 4.2, 0, 0.98 * np.sin(2 * np.pi * 60 * (t - 4.2)))
for n, v in (('sudden', np.stack([v, v], 1)), ('quiet', music(3, 44100, 2, 77) * 0.1)):
    wav(p('l_%s.wav' % n), pcm_bytes(to_int(v, 16), 16), 44100, 2, 16)
    run('ffmpeg', '-y', '-i', p('l_%s.wav' % n), '-c:a', 'alac', p('l_%s.m4a' % n)); add('l_%s.m4a' % n, kind='alac', pcm='l_%s.wav' % n, lossless='1')
# Vorbis and Opus
for k, (src, opts) in enumerate((('b', ('-q:a', '5')), ('m_00', ('-q:a', '2')), ('c_44100_16_4', ('-q:a', '5')), ('c_11025_16_6', ('-q:a', '5')), ('c_8000_16_1', ('-q:a', '5')), ('g_all', ('-q:a', '9')), ('s_zero_16', ('-q:a', '3')), ('t_100', ('-q:a', '5')))):
    n = 'v_%02d.ogg' % k
    run('ffmpeg', '-y', '-i', p(src + '.wav'), '-c:a', 'libvorbis', *opts, p(n)); add(n, kind='vorbis', **({'reference': 'none'} if src in ('s_zero_16', 't_100') else {}))  # FFmpeg does not trim these
for k, (src, opts) in enumerate((('b', ('-b:a', '128k')), ('m_00', ('-b:a', '24k')), ('c_48000_16_2', ('-b:a', '256k', '-frame_duration', '2.5')), ('c_8000_16_1', ('-b:a', '12k', '-application', 'voip')),
                                 ('g_all', ('-b:a', '96k', '-frame_duration', '60')), ('c_11025_16_6', ('-b:a', '256k', '-mapping_family', '1')), ('t_100', ('-b:a', '64k')))):
    n = 'o_%02d.opus' % k
    run('ffmpeg', '-y', '-i', p(src + '.wav'), '-c:a', 'libopus', *opts, p(n)); add(n, kind='opus')
# The other containers. "same" names a file that must give identical samples.
def ff(src, to, *o): run('ffmpeg', '-y', '-i', p(src), *o, p(to))
FR = ('-movflags', '+frag_keyframe+empty_moov+default_base_moof', '-frag_duration', '500000')
for src, o, to in (('b.wav', ('-c:a', 'pcm_s16be'), 'n_16.au'), ('w_f64.wav', ('-c:a', 'pcm_f64be'), 'n_f64.au'), ('b.wav', ('-c:a', 'pcm_mulaw'), 'n_ulaw.au'), ('b.wav', ('-c:a', 'pcm_alaw'), 'n_alaw.wav'),
                    ('b.wav', ('-c:a', 'pcm_mulaw'), 'n_ulaw.aifc'), ('c_96000_24_2.wav', ('-c:a', 'pcm_s24le'), 'n_24.w64'), ('b.wav', (), 'n_16.w64'), ('w_f32.wav', ('-c:a', 'pcm_f32le'), 'n_f32.w64'),
                    ('b.wav', ('-c:a', 'pcm_s16be'), 'n_16.caf'), ('c_96000_24_2.wav', ('-c:a', 'pcm_s24le'), 'n_24.caf'), ('w_f32.wav', ('-c:a', 'pcm_f32le'), 'n_f32.caf'), ('b.wav', ('-c:a', 'alac'), 'n_alac.caf'),
                    ('b.wav', ('-c:a', 'pcm_s16le'), 'n_16.mov'), ('c_96000_24_2.wav', ('-c:a', 'pcm_s24be'), 'n_24.mov'), ('b.wav', ('-c:a', 'pcm_s16le'), 'n_16.mka'), ('w_f32.wav', ('-c:a', 'pcm_f32le'), 'n_f32.mka'),
                    ('b.wav', ('-c:a', 'flac'), 'n_flac.mp4'), ('b.wav', ('-c:a', 'flac', *FR), 'n_flac_frag.mp4'), ('c_96000_24_2.wav', ('-c:a', 'flac'), 'n_flac.mka'), ('b.wav', ('-c:a', 'flac'), 'n_flac.oga'),
                    ('b.wav', ('-c:a', 'alac', *FR), 'n_alac_frag.mp4'), ('b.wav', ('-c:a', 'alac'), 'n_alac.mka')):
    ff(src, to, *o); add(to, kind='pcm', **({} if 'law' in to else {'pcm': src}), **({'reference': 'none'} if to == 'n_alac.caf' else {}))  # FFmpeg drops the last packet of this one
for src, to in (('v_00.ogg', 'n_vorbis.webm'), ('v_05.ogg', 'n_vorbis.mka'), ('o_00.opus', 'n_opus.webm'), ('o_04.opus', 'n_opus.mka'), ('o_00.opus', 'n_opus.mp4')):
    ff(src, to, '-c', 'copy', *(('-strict', '-2') if to.endswith('mp4') else ())); add(to, kind='opus' if 'opus' in to else 'vorbis', reference='none', same=src)
for a, b, to in (('v_00.ogg', 'v_05.ogg', 'n_chain.ogg'), ('v_00.ogg', 'v_00.ogg', 'n_chain_same.ogg'), ('o_00.opus', 'o_04.opus', 'n_chain.opus')):
    open(p(to), 'wb').write(open(p(a), 'rb').read() + open(p(b), 'rb').read()); add(to, kind='chain', reference='none', same=a, then=b)
# AAC. Its noise substitution makes random samples, which differ between decoders. It is off where samples are compared.
for k, (src, o) in enumerate((('b', ('-b:a', '192k')), ('m_05', ('-b:a', '64k')), ('m_06', ('-b:a', '48k')), ('c_11025_16_6', ('-b:a', '128k')), ('g_all', ('-b:a', '320k')), ('c_96000_24_2', ('-b:a', '256k')), ('c_48000_16_2', ('-b:a', '128k')), ('s_square_16', ('-b:a', '128k')))):
    n = 'q_%02d' % k
    ff(src + '.wav', n + '.m4a', '-c:a', 'aac', '-aac_pns', '0', *o); add(n + '.m4a', kind='aac')
    ff(n + '.m4a', n + '.aac', '-c', 'copy'); add(n + '.aac', kind='aac')
ff('b.wav', 'q_noise.m4a', '-c:a', 'aac', '-aac_pns', '1', '-b:a', '64k'); add('q_noise.m4a', kind='aac', reference='none')
for to, o in (('q_frag.mp4', FR), ('q_dash.mp4', ('-movflags', '+dash+empty_moov+default_base_moof+global_sidx', '-frag_duration', '500000')), ('q.mka', ()), ('q.ts', ())):
    ff('q_00.m4a', to, '-c', 'copy', *o); add(to, kind='aac', **({'reference': 'none'} if to == 'q_dash.mp4' else {}))  # the last packet is short, which FFmpeg ignores
fdk = os.path.join(out, 'fdk_enc')
if subprocess.run(['clang', '-O2', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'audio_fdk_enc.c'), '-o', fdk, '-lfdk-aac'], stderr=subprocess.DEVNULL).returncode == 0:
    for k, (src, aot, br) in enumerate((('b', 5, 64000), ('b', 29, 32000), ('m_05', 5, 32000), ('c_48000_16_2', 29, 40000), ('m_06', 5, 24000), ('b', 2, 192000))):
        n = 'q_he%d' % k
        run(fdk, p(src + '.wav'), p(n + '.aac'), str(aot), str(br)); add(n + '.aac', kind='aac', **({'reference': 'none'} if k in (4, 5) else {}))
        if k < 2: ff(n + '.aac', n + '.m4a', '-c', 'copy'); add(n + '.m4a', kind='aac')
# MP3 and AAC between data that is not music, or with their padding stored in another place: the samples must stay the same
def body(name): return open(p(name), 'rb').read()
def ape(n): # a tag with a picture in it that contains something like MP3 frames
    items = struct.pack('<II', n, 2) + b'Cover Art (Front)\0' + (body('m_00.mp3')[5000:9000] + bytes(range(251))) * (n // 4251 + 1)
    items = items[:8 + 18 + n]
    def end(flags): return b'APETAGEX' + struct.pack('<IIII', 2000, len(items) + 32, 1, flags) + bytes(8)
    return end(0xA0000000) + items + end(0x80000000)
def id3(version, text, size, more=0): # iTunes writes the padding as a comment; more: letters of another comment before it
    data = bytes([0]) + b'eng' + b'iTunSMPB\0' + text
    if text[:1] == b'\xFF': data = b'\1eng' + 'iTunSMPB\0'.encode('utf-16') + text # many programs store it like this
    def safe(v): return bytes((v >> 21 & 127, v >> 14 & 127, v >> 7 & 127, v & 127))
    n = len(data)
    front = {2: b'COM' + struct.pack('>I', n)[1:], 3: b'COMM' + struct.pack('>IH', n, 0), 4: b'COMM' + safe(n) + bytes(2)}[version]
    picture = {2: b'PIC' + struct.pack('>I', size)[1:], 3: b'APIC' + struct.pack('>IH', size, 0), 4: b'APIC' + safe(size) + bytes(2)}[version]
    letters = b'COMM' + struct.pack('>IH', more, 0) + b'\0eng\0' + b'x' * (more - 5) if more else b''
    tag = picture + (bytes(range(250)) * 120)[:size] + letters + front + data + bytes(300)
    return b'ID3' + bytes((version, 0, 0)) + safe(len(tag)) + tag
v1 = b'TAG' + bytes(125)
junk = bytes(np.random.default_rng(9).integers(0, 255, 3000, np.uint8)) # no byte is 0xFF, so nothing in it looks like a frame
def dress(j, name, picture):
    music1 = body(name)
    at, info = music1.index(b'LAME', 0, 4000), music1.index(b'Info', 0, 4000)
    delay, behind = music1[at + 21] << 4 | music1[at + 22] >> 4, (music1[at + 22] & 15) << 8 | music1[at + 23]
    all1 = struct.unpack('>I', music1[info + 8:info + 12])[0] * (1152 if music1[1] & 8 else 576)
    said = ' 00000000 %08X %08X %016X' % (delay, behind, all1 - delay - behind) + ' 00000000' * 8
    plain = music1[:at] + bytes(4) + music1[at + 4:]
    for n, d in (('junk', junk + music1), ('zeros', bytes(picture + 10000) + music1), ('ape', music1 + ape(picture)), ('ape_v1', music1 + ape(picture // 3) + v1), ('v1', music1 + v1),
                 ('lyrics', music1 + b'LYRICSBEGIN' + b'IND0000211' + b'LYR00100' + b'\xFF\xFB\x90\x64' * 25 + b'000129LYRICS200' + v1), ('both', junk + music1 + ape(picture // 7)),
                 ('smpb2', id3(2, said.encode(), picture // 2) + plain), ('smpb3', id3(3, said.encode(), picture // 2) + plain), ('smpb4', id3(4, said.encode(), picture // 2) + plain),
                 ('smpb16', id3(3, said.encode('utf-16'), picture // 2) + plain), ('smpb_ape', id3(4, said.encode(), picture // 2) + plain + ape(picture // 7) + v1),
                 *(('long_%d' % n, id3(3, said.encode(), picture // 2, n) + plain) for n in (511, 512, 513, 530, 2000, 65535, 65536, 65537)),
                 ('smpb_wrong', id3(3, said.encode(), picture // 2) + music1)): # the numbers of LAME have priority
        open(p(j + n + '.mp3'), 'wb').write(d); add(j + n + '.mp3', kind='mp3', reference='none', same=name)
dress('j_', 'm_01.mp3', 60000)
run('lame', '--quiet', '-b', '64', p('t_4097.wav'), p('m_tiny.mp3')); add('m_tiny.mp3', kind='mp3')
dress('jt_', 'm_tiny.mp3', 900) # small enough to be fuzzed whole
for n, d in (('j_ape.aac', body('q_00.aac') + ape(60000)), ('j_v1.aac', body('q_00.aac') + ape(300) + v1)):
    open(p(n), 'wb').write(d); add(n, kind='aac', reference='none', same='q_00.aac')
# MP4: the padding only in iTunSMPB, and the different kinds of fragments. Short files are read in one go, which FFmpeg
# treats differently.
ff('b.wav', 'j_plain.m4a', '-map_metadata', '-1', '-fflags', '+bitexact', '-c:a', 'aac', '-aac_pns', '0', '-b:a', '192k', '-use_editlist', '0')
d = body('j_plain.m4a')
def box(name, *parts): b = b''.join(parts); return struct.pack('>I', len(b) + 8) + name + b
moov = d.index(b'moov') - 4
count = struct.unpack('<I', body('b.wav')[body('b.wav').index(b'data') + 4:][:4])[0] // 4
frames = -(-(count + 1024) // 1024) * 1024
text = (' 00000000 %08X %08X %016X' % (1024, frames - 1024 - count, count) + ' 00000000' * 8).encode()
udta = box(b'udta', box(b'meta', bytes(4), box(b'hdlr', bytes(8), b'mdirappl', bytes(9)), box(b'ilst', box(b'----', box(b'mean', bytes(4), b'com.apple.iTunes'),
    box(b'name', bytes(4), b'iTunSMPB'), box(b'data', struct.pack('>II', 1, 0), text)))))
assert moov + struct.unpack('>I', d[moov:moov + 4])[0] == len(d) # moov must be the last box
open(p('j_smpb.m4a'), 'wb').write(d[:moov] + struct.pack('>I', len(d) - moov + len(udta)) + d[moov + 4:] + udta); add('j_smpb.m4a', kind='aac', reference='none', same='q_00.m4a')
for sec in ('0.35', '1.9'):
    A = ('-t', sec, '-c:a', 'aac', '-aac_pns', '0', '-b:a', '128k')
    ff('b.wav', 'j_%s.m4a' % sec, *A); add('j_%s.m4a' % sec, kind='aac')
    for n, fl, dur in (('dash', 'dash+delay_moov+global_sidx', '500000'), ('dash1', 'dash+delay_moov+global_sidx', '9000000'), ('dashes', 'dash+delay_moov', '500000'),
                       ('frag', 'frag_keyframe+delay_moov', '500000'), ('cmaf', 'cmaf+delay_moov', '500000')):
        n = 'j_%s_%s.mp4' % (n, sec)
        ff('b.wav', n, *A, '-movflags', fl, '-frag_duration', dur)
        add(n, kind='aac', **({'reference': 'none', 'same': 'j_%s.m4a' % sec} if 'dash' in n else {})) # only an index says where the last packet ends
# Cut out of a longer file: the first packet still has its original time, which must not become silence.
for src, to, o in (('b.wav', 'n_late.mka', ('-c:a', 'flac')), ('b.wav', 'n_late_alac.mka', ('-c:a', 'alac')), ('o_00.opus', 'n_late.webm', ('-c', 'copy')), ('o_00.opus', 'n_late.opus', ('-c', 'copy')), ('q_00.m4a', 'q_late.mka', ('-c', 'copy'))):
    run('ffmpeg', '-y', '-itsoffset', '1.5', '-i', p(src), *o, p(to)); add(to, kind='pcm' if src == 'b.wav' else 'opus' if src[0] == 'o' else 'aac', told='1', **({'pcm': src} if src == 'b.wav' else {'reference': 'none', 'same': src}))
# The first half has few bytes and the second many, so the estimated length is far too long.
for to, o in (('m_over.mp3', ('-c:a', 'libmp3lame', '-write_xing', '0', '-id3v2_version', '0')), ('q_over.aac', ('-c:a', 'aac', '-aac_pns', '0'))):
    ff('m_00.wav', 'over_1.' + to[-3:], *o, '-b:a', '32k'); ff('m_00.wav', 'over_2.' + to[-3:], *o, '-b:a', '320k')
    open(p(to), 'wb').write(body('over_1.' + to[-3:]) + body('over_2.' + to[-3:])); add(to, kind=to[-3:], reference='none')
# WMA Lossless. No program here writes it, so it is built in the simplest way, with uncompressed samples. A packet holds
# two and a half frames, and does not say where they end.
def wma_lossless(to, v, room=20000):
    bits, starts = [], []
    for k in range(0, len(v), 2048):
        starts.append(sum(map(len, bits)))
        bits.append('00010' + ''.join(format(int(x) & 0xffff, '016b') for x in v[k:k + 2048].T.reshape(-1)) + '01'[k + 2048 < len(v)])
    bits, each, data, times = ''.join(bits), room * 8 - 24, [], []
    for k, at in enumerate(range(0, len(bits), each)):
        first = next((i for i, s in enumerate(starts) if s >= at), len(starts) - 1)
        before = min(starts[first] - at, each) if starts[first] >= at else min(len(bits) - at, each)
        part = format(k % 16, '04b') + '10' + format(before, '018b') + bits[at:at + each]
        data.append(int(part.ljust(room * 8, '0'), 2).to_bytes(room, 'big')); times.append(first * 2048 * 1000 // 44100)
    def obj(guid, *parts): b = b''.join(parts); return bytes.fromhex(guid) + struct.pack('<Q', len(b) + 24) + b
    size, ms = room + 26, len(v) * 1000 // 44100
    fmt = struct.pack('<HHIIHHH', 0x163, 2, 44100, 88200, room, 16, 18) + struct.pack('<HIQHH', 16, 3, 0, 1, 0)
    file = obj('a1dcab8c47a9cf118ee400c00c205365', bytes(16), struct.pack('<QQQQQQIIII', 0, 0, len(data), ms * 10000, ms * 10000, 0, 2, size, size, 88200 * 8))
    stream = obj('9107dcb7b7a9cf118ee600c00c205365', bytes.fromhex('409e69f84d5bcf11a8fd00805f5c442b'), bytes.fromhex('0057fb20555bcf11a8fd00805f5c442b'), struct.pack('<QIIHI', 0, len(fmt), 0, 1, 0), fmt)
    packets = b''.join(b'\x82\0\0\0\x5d' + struct.pack('<IH', t, 400) + struct.pack('<BBIBII', 0x81, k & 255, 0, 8, room, t) + x for k, (x, t) in enumerate(zip(data, times)))
    open(p(to), 'wb').write(obj('3026b2758e66cf11a6d900aa0062ce6c', struct.pack('<IBB', 2, 1, 2), file, stream) + obj('3626b2758e66cf11a6d900aa0062ce6c', bytes(16), struct.pack('<QH', len(data), 0x101), packets))
wav(p('w_lossless.wav'), pcm_bytes(base[:43 * 2048], 16), 44100, 2, 16)
wma_lossless('w_lossless.wma', base[:43 * 2048]); add('w_lossless.wma', kind='pcm', pcm='w_lossless.wav', lossless='1')
# Musepack: no free program writes it today, so these two are cut from FFmpeg's own test files.
here = os.path.dirname(os.path.abspath(__file__))
run(sys.executable, os.path.join(here, 'audio_musepack.py'), out)
add('musepack7.mpc', kind='mpc', reference='none', samples='70000'); add('musepack8.mpc', kind='mpc', reference='none', samples='70000', near='musepack7.mpc')
for n, rate in (('y_64.dsf', 2822400), ('y_64.dff', 2822400), ('y_128.dsf', 5644800), ('y_48.dsf', 3072000)):
    run(sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../tools/dsd.py'), p(n), str(rate), '0.3'); add(n, kind='dsd', reference='none')
run('wavpack', '-q', '-y', p('y_64.dsf'), '-o', p('k_dsd.wv')); add('k_dsd.wv', kind='dsd', reference='none', lossless='0')
if speed:
    for n, sec, rate, bits, seed in (('x_16_44', 90, 44100, 16, 501), ('x_24_96', 45, 96000, 24, 502), ('x_24_192', 25, 192000, 24, 503)):
        wav(p(n + '.wav'), pcm_bytes(to_int(music(sec, rate, 2, seed), bits), bits), rate, 2, bits)
        flac(n + '.wav', n + '.flac', '-8' if '192' in n else '-5')
    flac('x_16_44.wav', 'x_16_44_l8.flac', '-8')
    run('lame', '--quiet', '-b', '320', p('x_16_44.wav'), p('x_320.mp3'))
    run('lame', '--quiet', '-V2', p('x_16_44.wav'), p('x_v2.mp3'))
    run('ffmpeg', '-y', '-i', p('x_16_44.wav'), '-c:a', 'alac', p('x_16_44.m4a'))
    run('ffmpeg', '-y', '-i', p('x_24_96.wav'), '-c:a', 'alac', '-sample_fmt', 's32p', p('x_24_96.m4a'))
    run('wavpack', '-q', '-y', p('x_16_44.wav'), '-o', p('x_16_44.wv'))
    run('ffmpeg', '-y', '-i', p('x_16_44.wav'), '-c:a', 'libvorbis', '-q:a', '6', p('x_16_44.ogg'))
    run('ffmpeg', '-y', '-i', p('x_16_44.wav'), '-c:a', 'libopus', '-b:a', '160k', p('x_16_44.opus'))
# Encrypted like the files of music services: these must be refused. No program here writes the kinds of iTunes and
# Audible, so only the mark that identifies them is put in.
ff('b.wav', 'enca.m4a', '-t', '1', '-c:a', 'aac', '-encryption_scheme', 'cenc-aes-ctr', '-encryption_key', '00112233445566778899aabbccddeeff', '-encryption_kid', '0' * 31 + '1')
d = open(p('enca.m4a'), 'rb').read()
for mark in (b'drms', b'aavd'): open(p(mark.decode() + '.m4a'), 'wb').write(d.replace(b'enca', mark))
for n in ('enca', 'drms', 'aavd'): add(n + '.m4a', kind='encrypted', reference='none')
# WebM and WMA: no program here encrypts them. The marks are put in as the formats describe them; in WebM the packets
# are turned into noise too.
def el(name, *parts): b = b''.join(parts); return bytes.fromhex(name) + (len(b) | 1 << 56).to_bytes(8, 'big') + b
def size_at(d, i): n = 9 - d[i].bit_length(); return int.from_bytes(d[i:i + n], 'big') & (1 << 7 * n) - 1, i + n
def webm(to, mark, tracks=1, noise=True): # mark: put into the last of the tracks
    d = subprocess.run(['ffmpeg', '-i', p('o_00.opus')] + ['-map', '0:a'] * tracks + ['-t', '1', '-c', 'copy', '-f', 'webm', '-'],
        capture_output=True, check=True).stdout
    seek = d.index(bytes.fromhex('114D9B74')); n, at = size_at(d, seek + 4); d = d[:seek] + d[at + n:] # the positions it lists will change
    tracks = d.index(bytes.fromhex('1654AE6B')); size, at = size_at(d, tracks + 4)
    entries, i = [], at
    while i < at + size: n, i = size_at(d, i + 1); entries.append(d[i:i + n]); i += n
    entries[-1] += mark
    music = np.frombuffer(d[at + size:], np.uint8).copy()
    r, i = np.random.default_rng(21), 0
    while noise and i < len(music): # clusters, and the blocks in them
        if music[i] == 0x1F: i = size_at(d, at + size + i + 4)[1] - at - size; continue
        if music[i] not in (0xE7, 0xA3): break
        n, k = size_at(d, at + size + i + 1); i = k - at - size
        if n > 8: music[i + 4:i + n] ^= r.integers(0, 256, n - 4, np.uint8)
        i += n
    open(p(to), 'wb').write(d[:tracks] + el('1654AE6B', *[el('AE', e) for e in entries]) + music.tobytes())
def coding(*parts): return el('6D80', el('6240', el('5031', b'\0'), el('5032', b'\1'), *parts))
webm('locked.webm', coding(el('5033', b'\1'), el('5035', el('47E1', b'\5'), el('47E2', bytes(range(16)))))) # AES, and the id of the key
webm('locked_no_key.webm', coding(el('5033', b'\1')))
webm('locked_far.webm', el('EC', bytes(40000)) + coding(el('5035', el('47E1', b'\5')))) # beyond the part that is read at once
for n in ('locked', 'locked_no_key', 'locked_far'): add(n + '.webm', kind='encrypted', reference='none')
webm('open_1.webm', coding(el('5033', b'\0'), el('5034', el('4254', b'\3'), el('4255', b''))), noise=False) # compressed, not encrypted
webm('open_2.webm', coding(el('5033', b'\1')), 2, noise=False) # the other track is encrypted
for n in '12': add('open_%s.webm' % n, kind='opus')
ff('b.wav', 'open.wma', '-t', '1', '-c:a', 'wmav2')
d = body('open.wma')
for n, guid in enumerate(('fbb3112223bdd211b4b700a0c955fc6e', '14e68a292226174cb935dae07ee9289c', '338505438169e6499b74ad12cb86d58c')):
    b = b''.join(struct.pack('<I', len(x)) + x for x in (b'secret', b'DRM\0', b'key\0', b'http://x.invalid\0'))
    b = bytes.fromhex(guid) + struct.pack('<Q', len(b) + 24) + b
    size, count = struct.unpack('<QI', d[16:28])
    open(p('locked_%d.wma' % n), 'wb').write(d[:16] + struct.pack('<QI', size + len(b), count + 1) + d[28:30] + b + d[30:]); add('locked_%d.wma' % n, kind='encrypted', reference='none')
# Older formats that people still have, also from films and phones. The time stamps in WMA files are rough, and those of
# raw AC-3 and DTS are rounded. No samples may be dropped or inserted because of that.
i = 0
for c, to, rates, o in (('wmav1', 'wma', (44100, 32000, 22050), ('-b:a', '96k')), ('wmav2', 'wma', (48000, 44100, 22050, 16000), ('-b:a', '128k')), ('ac3', 'ac3', (48000, 44100, 32000), ('-b:a', '192k')),
                        ('eac3', 'eac3', (48000, 44100), ('-b:a', '192k')), ('dca', 'dts', (48000, 44100), ('-b:a', '768k', '-strict', '-2')), ('mp2', 'mp2', (48000, 44100, 22050), ('-b:a', '128k')),
                        ('tta', 'tta', (44100, 96000), ()), ('truehd', 'thd', (48000, 44100), ('-strict', '-2')), ('mlp', 'mlp', (48000, 44100), ('-strict', '-2')), ('adpcm_ms', 'wav', (44100,), ()),
                        ('adpcm_ima_wav', 'wav', (44100,), ()), ('libspeex', 'spx', (16000, 8000), ()), ('libopencore_amrnb', 'amr', (8000,), ('-ac', '1', '-b:a', '12.2k'))):
    for rate in rates:
        n = 'x_%s_%d' % (c, rate)
        wav(p('x.wav'), pcm_bytes(to_int(music(3.1, rate, 2, 700 + i), 16), 16), rate, 2, 16); i += 1
        try: ff('x.wav', n + '.' + to, '-c:a', c, *o)
        except subprocess.CalledProcessError: continue # this FFmpeg cannot write it
        # FFmpeg cuts music off the start of WMA, leaves padding at the end of ADPCM, and returns 16 bits for MP2
        k = dict(kind='pcm' if c in ('tta', 'truehd', 'mlp') or 'adpcm' in c else 'aac', **({'reference': 'none'} if c[:3] == 'wma' or 'adpcm' in c or c in ('mp2', 'libspeex') else {}))
        add(n + '.' + to, **k)
        if c in ('wmav2', 'ac3', 'eac3', 'dca', 'mp2'):
            ff(n + '.' + to, n + '.mka', '-c', 'copy', *o[2:]); add(n + '.mka', **k)
        if c in ('ac3', 'dca'): # in a WAV file, as on a CD: a player that does not recognise it plays noise at full volume
            ff(n + '.' + to, 'x.spdif', '-c', 'copy', '-f', 'spdif'); run('ffmpeg', '-y', '-f', 's16le', '-ar', str(rate), '-ac', '2', '-i', p('x.spdif'), '-c', 'copy', p(n + '_cd.wav'))
            add(n + '_cd.wav', kind='aac', reference='none', same=n + '.' + to)
        if c in ('ac3', 'dca', 'mp2'): ff(n + '.' + to, n + '.wav', '-c', 'copy'); add(n + '.wav', **k)
open(p('n_chain_flac.oga'), 'wb').write(body('n_flac.oga') * 2); add('n_chain_flac.oga', kind='pcm', reference='none', same='n_flac.oga', then='n_flac.oga')
# A recording that was interrupted or came through a pipe: its size is not in the file.
d = body('b.wav'); at = d.index(b'data') + 4
for i, size in enumerate((0xffffffff, 0x7fffffff, 0)):
    n = 'n_endless_%d.wav' % i
    open(p(n), 'wb').write(d[:4] + struct.pack('<I', size) + d[8:at] + struct.pack('<I', size) + d[at + 4:]); add(n, kind='pcm', reference='none', same='b.wav')
# Compressed music after a pause: it must not be played as noise, and must keep its length.
for n in ('x_ac3_44100', 'x_ac3_48000', 'x_dca_44100', 'x_dca_48000'):
    if not os.path.exists(p(n + '_cd.wav')): continue
    d = body(n + '_cd.wav'); at = d.index(b'data') + 8
    for i, quiet in enumerate((1536 * 4 * 3, 40000, 700000)):
        to = '%s_late%d.wav' % (n, i); x = bytes(quiet) + d[at:]
        open(p(to), 'wb').write(d[:4] + struct.pack('<I', at - 8 + len(x)) + d[8:at - 4] + struct.pack('<I', len(x)) + x); add(to, kind='aac', reference='none', behind=n + '_cd.wav', quiet=str(quiet // 4))
for c in ('adpcm_ms', 'adpcm_ima_wav'):
    ff('b.wav', 'n_%s.w64' % c, '-c:a', c); ff('b.wav', 'n_%s.wav' % c, '-c:a', c)
    add('n_%s.wav' % c, kind='pcm', reference='none'); add('n_%s.w64' % c, kind='pcm', reference='none', same='n_%s.wav' % c)
# Ogg pages as old encoders cut them: each is full, wherever the packets end.
def crc(d):
    c = 0
    for b in d:
        c ^= b << 24
        for _ in range(8): c = (c << 1 ^ 0x04c11db7 if c >> 31 else c << 1) & 0xffffffff
    return c
def old_pages(src, to, room):
    d, at, packets, part = body(src), 0, [], b''
    while at < len(d):
        end, serial, n = struct.unpack('<q', d[at + 6:at + 14])[0], d[at + 14:at + 18], d[at + 26]
        i = at + 27 + n
        for size in d[at + 27:at + 27 + n]:
            part += d[i:i + size]; i += size
            if size < 255: packets.append(part); part = b''
        at = i
    pages, laces, data, time, done, before = [], [], b'', -1, 0, 0
    def page(flags):
        nonlocal laces, data, time
        head = b'OggS\0' + bytes([flags]) + struct.pack('<q', time) + serial + struct.pack('<I', len(pages)) + bytes(4) + bytes([len(laces)]) + bytes(laces)
        pages.append(head[:22] + struct.pack('<I', crc(head + data)) + head[26:] + data)
        laces, data, time = [], b'', -1
    for k, x in enumerate(packets):
        for j in range(len(x) // 255 + 1):
            if len(laces) == room and k > 2: page(cont)
            if not laces: cont = 1 if j else 0
            laces.append(min(255, len(x) - j * 255)); data += x[j * 255:j * 255 + 255]
        if k > 2: # libvorbis has two modes, one for each block size
            block = 1 << (packets[0][28] >> 4 if x[0] & 2 else packets[0][28] & 15)
            done, before = done + (before + block) // 4 if before else 0, block
        time = 0 if k < 3 else end if k == len(packets) - 1 else done
        if k in (0, 2): page(2 if k == 0 else 0)
    page(cont | 4)
    open(p(to), 'wb').write(b''.join(pages))
for src, room in (('v_00.ogg', 17), ('v_00.ogg', 255), ('v_05.ogg', 60), ('v_05.ogg', 5)):
    n = 'v_pages_%s_%d.ogg' % (src[2:4], room); old_pages(src, n, room); add(n, kind='vorbis', reference='none', same=src)
# A recording of a radio stream: the headers, and then what was sent from some moment on, with its original time. None of
# it is silence. "ends" names the file whose end it is. It makes a difference whether much or little was sent before.
wav(p('r.wav'), pcm_bytes(to_int(music(14, 44100, 2, 900), 16), 16), 44100, 2, 16)
for c, o in (('vorbis', ('-c:a', 'libvorbis', '-q:a', '5')), ('flac', ('-c:a', 'flac', '-f', 'ogg'))):
    ff('r.wav', 'r_%s.ogg' % c, *o, '-page_duration', '300000'); add('r_%s.ogg' % c, kind='vorbis' if c == 'vorbis' else 'pcm')
    d, at, pages = body('r_%s.ogg' % c), 0, []
    while at < len(d):
        end = at + 27 + d[at + 26] + sum(d[at + 27:at + 27 + d[at + 26]])
        pages.append(d[at:end]); at = end
    head = 1 + max(i for i, x in enumerate(pages) if x[6:14] == bytes(8))
    for skip in (2, 9, len(pages) - head - 3):
        n = 'r_%s_%d.ogg' % (c, skip)
        open(p(n), 'wb').write(b''.join(pages[:head] + pages[head + skip:])); add(n, kind='vorbis' if c == 'vorbis' else 'pcm', reference='none', ends='r_%s.ogg' % c)
# All time stamps, which are in milliseconds, are moved by a fraction of one: seeking must still find the right packet.
wav(p('r48.wav'), pcm_bytes(to_int(music(8, 48000, 2, 901), 16), 16), 48000, 2, 16)
ff('r48.wav', 'r_48.ogg', '-c:a', 'libvorbis', '-q:a', '5'); add('r_48.ogg', kind='vorbis')
ff('r_48.ogg', 'r_48.mka', '-c', 'copy'); add('r_48.mka', kind='vorbis', reference='none', same='r_48.ogg')
# WMA whose first packet has a late time: this must not become silence at the end.
ff('r.wav', 'x_wma_r.wma', '-c:a', 'wmav2', '-b:a', '128k'); add('x_wma_r.wma', kind='aac', reference='none', told='1')
run('ffmpeg', '-y', '-itsoffset', '5', '-i', p('r.wav'), '-c:a', 'wmav2', '-b:a', '128k', p('x_wma_late.wma')); add('x_wma_late.wma', kind='aac', reference='none', told='1', same='x_wma_r.wma')
json.dump(man, open(p('manifest.json'), 'w'), indent=0)
print(len(man), 'files')
