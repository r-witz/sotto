// WMA files (ASF), which are made of objects identified by GUIDs of 16 bytes. Everything of interest is in the header
// object, which contains the others.
#include "tags_in.h"

static void put_text(so_in *in, u32 what, u32 rank, u32 type, so_flow *f, u32 size, bool library) {
    const u8 *p;
    if (type == 0) so_put_flow(in, what, rank, SO_UTF16LE, f, size);
    // Numbers. A boolean (type 2) has 2 bytes in the metadata objects (`library`) and 4 in the content description.
    else if (type >= 2 && type <= 5 && size >= 2 && what < SO_WHATS && (p = so_flow_get(f, SO_MIN(size, 4u))))
        so_put_number(in, what, size >= 4 && !(library && type == 2) ? so_l32(p) : so_l16(p), 0);
}

static void attribute(so_in *in, const char *name, u32 n, u32 type, so_flow f, u32 size, bool library) {
    const u8 *p;
    u32 rank = 0;
    if (n == 8 && !memcmp(name, "WM/Track", 8)) return; // counts from 0, and WM/TrackNumber is always there too
    if (n != 10 || memcmp(name, "WM/Picture", 10)) {
        u32 what = so_what(name, n, &rank);
        put_text(in, what, what == SO_ARTIST || what == SO_COMMENT ? 0 : rank, type, &f, size, library); // "Author" is the usual name in WMA
        return;
    }
    size_t some = so_some(in, f.at, SO_MIN(size, 2048u), &p), i = 5;
    if (some < 9) return;
    u32 kind = p[0], bytes = so_l32(p + 1);
    for (int k = 0; k < 2; k++) { while (i + 1 < some && (p[i] || p[i + 1])) i += 2; i += 2; }
    if (i >= some || !so_flow_skip(&f, i)) return;
    so_put_picture(in, kind, &f, SO_MIN(bytes, size - (u32)i), 0);
}

static u32 narrow(const u8 *p, u32 bytes, char out[64]) { // turns a UTF-16 name into ASCII
    u32 n = 0;
    for (u32 i = 0; i + 1 < bytes && n < 63 && (p[i] || p[i + 1]); i += 2) out[n++] = p[i + 1] ? '?' : (char)p[i];
    return n;
}

static void objects(so_in *in, u64 at, u64 end, bool extension) {
    static const char ids[][9] = { "\xa1\xdc\xab\x8c\x47\xa9\xcf\x11", "\x91\x07\xdc\xb7\xb7\xa9\xcf\x11", "\x33\x26\xb2\x75\x8e\x66\xcf\x11",
        "\x40\xa4\xd0\xd2\x07\xe3\xd2\x11",
        "\xb5\x03\xbf\x5f\x2e\xa9\xcf\x11", "\xea\xcb\xf8\xc5\xaf\x5b\x77\x48", "\x94\x1c\x23\x44\x98\x94\xd1\x49" };
    enum { FILE_INFO, STREAM, CONTENT, MORE_CONTENT, EXTENSION, METADATA, LIBRARY };
    const u8 *p;
    char name[64];
    u64 more = 0, more_end = 0;
    for (u64 next; end - at >= 24 && (p = so_get(in, at, 24)); at = next) {
        u64 size = so_l64(p + 16), body = at + 24;
        u32 what = 0;
        while (what < SO_LEN(ids) && memcmp(ids[what], p, 8)) what++;
        if (size < 24) break;
        next = size < end - at ? at + size : end;
        so_flow f = { .in = in, .at = body, .left = next - body };
        if (what == FILE_INFO && (p = so_get(in, body, 72))) { // the play time includes the preroll
            u64 play = so_l64(p + 40), wait = so_l64(p + 56);
            if (wait < 1 << 30 && play > wait * 10000) so_length(in, play - wait * 10000, 10000000, false);
        } else if (what == STREAM && (p = so_get(in, body, 54))) {
            if (so_is(p, "\xc0\xef\x19\xbc")) in->out->video = true;
            u32 bytes = so_l32(p + 40);
            bool sound = so_is(p, "\x40\x9e\x69\xf8") && !in->out->format.rate && bytes >= 16;
            if (sound && (p = so_get(in, body + 54, SO_MIN(bytes, 40u)))) {
                so_wave_format(in, p, SO_MIN(bytes, 40u));
                in->told = so_l32(p + 8) * 8ull;
            }
        } else if (what == CONTENT && (p = so_flow_get(&f, 10))) {
            static const u8 whats[4] = { SO_TITLE, SO_ARTIST, SO_NOTHING, SO_COMMENT };
            u16 sizes[4];
            for (u32 i = 0; i < 4; i++) sizes[i] = so_l16(p + i * 2);
            for (u32 i = 0; i < 4; i++) so_put_flow(in, whats[i], 0, SO_UTF16LE, &f, sizes[i]);
        } else if (what == MORE_CONTENT && (p = so_flow_get(&f, 2))) {
            for (u32 count = so_l16(p); count && (p = so_flow_get(&f, 2)); count--) {
                u32 n = so_l16(p), chars, type, bytes;
                if (!(p = so_flow_get(&f, n))) break;
                chars = narrow(p, n, name);
                if (!(p = so_flow_get(&f, 4))) break;
                type = so_l16(p);
                bytes = so_l16(p + 2);
                if (bytes <= f.left) attribute(in, name, chars, type, f, bytes, false);
                if (!so_flow_skip(&f, bytes)) break;
            }
        } else if ((what == METADATA || what == LIBRARY) && (p = so_flow_get(&f, 2))) {
            for (u32 count = so_l16(p); count && (p = so_flow_get(&f, 12)); count--) {
                u32 n = so_l16(p + 4), type = so_l16(p + 6), bytes = so_l32(p + 8), chars;
                if (!(p = so_flow_get(&f, n))) break;
                chars = narrow(p, n, name);
                if (bytes <= f.left) attribute(in, name, chars, type, f, bytes, true);
                if (!so_flow_skip(&f, bytes)) break;
            }
        } else if (what == EXTENSION && next - body > 22) { more = body + 22; more_end = next; }
    }
    if (more && !extension) objects(in, more, more_end, true); // read last, because it holds further values of fields that come after it
}

bool so_asf(so_in *in, u64 at) {
    const u8 *p = so_get(in, at, 30);
    if (!p) return false;
    u64 size = so_l64(p + 16), left = in->file->size - at, end = at + SO_MIN(size, left);
    in->sound = left - SO_MIN(size, left);
    if (end - at > 30) objects(in, at + 30, end, false);
    return in->out->format.rate != 0;
}
