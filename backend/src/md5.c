// MD5 (RFC 1321). Used only to sign in to Subsonic servers, which require it.
#include "net.h"

void so_md5(const void *bytes, size_t size, char hex[33]) {
    static const u32 k[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
    };
    static const u8 turn[4][4] = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } };
    u32 h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    for (size_t part = 0; part <= (size + 8) / 64; part++) { // the text, a 1 bit, zeros, and the length in the last 8 bytes
        u8 block[64] = { 0 };
        size_t from = SO_MIN(part * 64, size), n = SO_MIN(size - from, (size_t)64);
        if (n) memcpy(block, (const u8 *)bytes + from, n);
        if (n < 64 && part == size / 64) block[n] = 0x80;
        if (part == (size + 8) / 64) { u64 bits = (u64)size * 8; memcpy(block + 56, &bits, 8); }
        u32 a = h[0], b = h[1], c = h[2], d = h[3];
        for (u32 i = 0; i < 64; i++) {
            u32 f = i < 16 ? (b & c) | (~b & d) : i < 32 ? (d & b) | (~d & c) : i < 48 ? b ^ c ^ d : c ^ (b | ~d);
            u32 g = i < 16 ? i : i < 32 ? (5 * i + 1) & 15 : i < 48 ? (3 * i + 5) & 15 : (7 * i) & 15, r = turn[i >> 4][i & 3];
            u32 x = a + f + k[i] + so_l32(block + g * 4);
            a = d; d = c; c = b;
            b += x << r | x >> (32 - r);
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        so_clear(block, sizeof block); // it may hold a password
    }
    for (u32 i = 0; i < 16; i++) {
        u32 v = h[i >> 2] >> (i & 3) * 8 & 255;
        hex[i * 2] = "0123456789abcdef"[v >> 4];
        hex[i * 2 + 1] = "0123456789abcdef"[v & 15];
    }
    hex[32] = 0;
}
