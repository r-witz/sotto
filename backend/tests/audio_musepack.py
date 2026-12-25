#!/usr/bin/env python3
"""Two short Musepack files for the tests, versions 7 and 8. No free program writes them today, so they are cut from FFmpeg's own test files.

usage: audio_musepack.py OUT_DIR    The originals are downloaded once, into the folder above OUT_DIR.
"""
import hashlib, os, struct, sys, urllib.request

SOURCE = 'https://fate-suite.ffmpeg.org/musepack/'
SHA256 = {
    'inside-mp7.mpc': '0e23d692f39d3c874286ef0b479ec8d1d1586fdcf93b906dee316fc11b694301',
    'inside-mp8.mpc': '62ee2237bd95e7704d9835abb6bcca694e5a29ba8ea76d34cb6ecdac0e8b5fac',
}
SAMPLES = 70000


def fetch(name, folder):
    path = os.path.join(folder, name)
    if not os.path.exists(path):
        with urllib.request.urlopen(SOURCE + name, timeout=60) as answer, open(path, 'wb') as file:
            file.write(answer.read())
    data = open(path, 'rb').read()
    if hashlib.sha256(data).hexdigest() != SHA256[name]:
        os.remove(path)
        sys.exit(name + ' is not the file it should be')
    return data


def version_7(data):
    """A header of 24 bytes, then a stream of bits in little-endian words. Each frame starts with its length in 20 bits."""
    words = struct.unpack('<%dI' % ((len(data) - 24) // 4), data[24:24 + (len(data) - 24) // 4 * 4])

    def bits(at, count):
        pair = words[at // 32] << 32 | (words[at // 32 + 1] if at // 32 + 1 < len(words) else 0)
        return pair >> (64 - at % 32 - count) & ((1 << count) - 1)

    at = 8
    for _ in range(63):
        at += 20 + bits(at, 20)
    out = bytearray(data[:24 + (at + 31) // 32 * 4])
    struct.pack_into('<I', out, 4, 61)  # frames
    last = struct.unpack_from('<I', out, 20)[0]
    struct.pack_into('<I', out, 20, last & 0x800FFFFF | 880 << 20)  # samples in the last frame
    return out


def version_8(data):
    """Packets: a name of two letters, a size, the content. Kept up to the first packet with sound."""

    def number(at):
        value = 0
        while True:
            value = value << 7 | data[at] & 127
            at += 1
            if not data[at - 1] & 128: return value

    at, out = 4, bytearray(b'MPCK')
    while True:
        name, size = data[at:at + 2], number(at + 2)
        packet = bytearray(data[at:at + size])
        if name == b'SH': packet[8:11] = bytes([128 | SAMPLES >> 14, 128 | SAMPLES >> 7 & 127, SAMPLES & 127])
        if name in (b'SH', b'RG', b'EI', b'AP'): out += packet
        at += size
        if name == b'AP': return out + b'SE\x03'


if __name__ == '__main__':
    out = sys.argv[1]
    above = os.path.dirname(os.path.abspath(out))
    open(os.path.join(out, 'musepack7.mpc'), 'wb').write(version_7(fetch('inside-mp7.mpc', above)))
    open(os.path.join(out, 'musepack8.mpc'), 'wb').write(version_8(fetch('inside-mp8.mpc', above)))
