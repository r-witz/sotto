// ID3v2 tags in front of the music, and the tags at the end of a file: ID3v1, APEv2, Lyrics3 and ID3v2 again.
#include "tags_in.h"
#include <math.h>
#include <stdio.h>

enum { AT_START = 0, APE = 4, LYRICS3 = 8, ID3V1 = 12, MORE_ID3 = 16 }; // so_in.kind: the lowest wins

static u32 synchsafe(const u8 *p) { return (u32)(p[0] & 127) << 21 | (u32)(p[1] & 127) << 14 | (u32)(p[2] & 127) << 7 | (p[3] & 127); }

static bool frame_name(const u8 *p, u32 size) {
    for (u32 i = 0; i < size; i++) if (!((p[i] >= 'A' && p[i] <= 'Z') || (i && p[i] >= '0' && p[i] <= '9'))) return false;
    return true;
}

static size_t text_end(const u8 *p, size_t size, u32 coding) { // the position of the terminating zero, or size
    if (coding != SO_UTF16 && coding != SO_UTF16BE) { const u8 *zero = memchr(p, 0, size); return zero ? (size_t)(zero - p) : size; }
    for (size_t i = 0; i + 1 < size; i += 2) if (!p[i] && !p[i + 1]) return i;
    return size;
}
// The position after the terminator.
static size_t behind(size_t end, size_t size, u32 coding) { return SO_MIN(end + (coding == SO_UTF16 || coding == SO_UTF16BE ? 2 : 1), size); }

static u32 plain_name(const u8 *p, size_t size, u32 coding, char out[64]) { // a description reduced to ASCII, enough to recognise it
    u32 n = 0;
    bool wide = coding == SO_UTF16 || coding == SO_UTF16BE;
    for (size_t i = 0; i < size && n < 64; i++) if (p[i] && (!wide || (p[i] != 0xff && p[i] != 0xfe))) out[n++] = (char)p[i];
    return n;
}

// Turns synchronised lyrics (SYLT) into LRC. An entry may be a syllable, a word or a line. If any entry has a line
// break, only a break starts a new line; otherwise every entry is a line. The first pass looks for breaks, the second
// writes.
static void timed_lyrics(so_in *in, const u8 *p, size_t size) {
    if (size < 7 || p[0] > 3 || p[4] != 2 || p[5] > 2) return; // times in milliseconds only; lyrics or a transcript, not chords or events
    u32 coding = p[0];
    size_t at = 6 + behind(text_end(p + 6, size - 6, coding), size - 6, coding);
    bool big = coding == SO_UTF16BE, lines = false;
    if (coding == SO_UTF16) big = so_utf16_is_big(p + at, size - at);
    // An entry takes at least 5 bytes and becomes at most 14 plus its text. `words` holds the text of one entry.
    char *out = so_resize(NULL, size + 8, 7), *words = out ? out + (size + 8) * 4 : NULL;
    if (!out) { in->problem = SOTTO_NO_MEMORY; return; }
    u32 n = 0;
    for (int pass = 0; pass < 2; pass++) {
        bool order = big, fresh = true;
        for (size_t i = at; i < size;) {
            size_t end = text_end(p + i, size - i, coding), next = i + behind(end, size - i, coding);
            if (next + 4 > size) break;
            u32 ms = so_b32(p + next), m = (u32)end;
            if (coding == SO_UTF16 || coding == SO_UTF16BE) m = so_from_utf16(p + i, end, &order, words);
            else memcpy(words, p + i, end);
            i = next + 4;
            if (!pass) { lines |= memchr(words, '\n', m) || memchr(words, '\r', m); continue; }
            u32 from = 0, to = m;
            while (from < to && (words[from] == '\n' || words[from] == '\r')) { from++; fresh = true; }
            bool closes = false;
            while (from < to && (words[to - 1] == '\n' || words[to - 1] == '\r')) { to--; closes = true; }
            if (fresh || !lines) n += (u32)snprintf(out + n, 16, "%s[%02u:%02u.%03u]", n ? "\n" : "", SO_MIN(ms / 60000, 999u), ms / 1000 % 60, ms % 1000);
            for (; from < to; from++) out[n++] = words[from] == '\n' || words[from] == '\r' ? ' ' : words[from];
            fresh = closes;
        }
    }
    so_put(in, SO_LYRICS, 0, coding == SO_LATIN ? SO_LATIN : SO_UTF8, out, n);
    so_free(out);
}

static void volume(so_in *in, const u8 *p, size_t size) { // RVA2
    char name[64];
    size_t end = text_end(p, size, SO_LATIN);
    bool album = plain_name(p, end, SO_LATIN, name) >= 5 && (name[0] | 32) == 'a' && (name[1] | 32) == 'l';
    for (size_t i = end + 1; i + 4 <= size;) {
        u32 bits = p[i + 3], bytes = (bits + 7) / 8;
        if (i + 4 + bytes > size) return;
        if (p[i] == 1) { // the master volume
            so_put_gain(in, album ? SO_ALBUM_GAIN : SO_TRACK_GAIN, (i16)so_b16(p + i + 1) / 512.0);
            double peak = 0;
            for (u32 k = 0; k < bytes; k++) peak = peak * 256 + p[i + 4 + k];
            if (bits && peak > 0) so_put_gain(in, album ? SO_ALBUM_PEAK : SO_TRACK_PEAK, ldexp(peak, 1 - (int)bits));
        }
        i += 4 + bytes;
    }
}

// Frames whose text follows a language, a description or an owner, and frames with binary content. p: the n bytes of
// the frame.
static void special_frame(so_in *in, const u8 *id, const u8 *p, size_t n) {
    u32 coding = p[0], rank = 0;
    char name[64];
    if (so_is(id, "RVA2")) { volume(in, p, n); return; }
    if (so_is(id, "UFID")) {
        size_t end = text_end(p, n, SO_LATIN);
        if (end == 22 && !memcmp(p, "http://musicbrainz.org", 22)) so_put(in, SO_MB_TRACK, 0, SO_LATIN, p + end, n - end);
        return;
    }
    if (coding > SO_UTF8) return;
    if (so_is(id, "SYLT")) { timed_lyrics(in, p, n); return; }
    size_t from = so_is(id, "TXXX") ? 1 : 4; // the others have a language first
    if (n <= from) return;
    size_t end = text_end(p + from, n - from, coding), text = from + behind(end, n - from, coding);
    u32 size = plain_name(p + from, end, coding, name), what = SO_LYRICS;
    if (id[0] == 'T') { what = so_what(name, size, &rank); rank += what == SO_ALBUM_ARTIST; } // TPE2 wins: a duplicate is not a second artist
    else if (id[0] == 'C') { // skips the comments that programs keep for their own use
        what = size >= 4 && !memcmp(name, "iTun", 4) ? so_what(name, size, &rank) : size >= 9 && !memcmp(name, "Songs-DB_", 9) ? SO_NOTHING : SO_COMMENT;
        rank = size ? 1 : 0;
    } else rank = 1;
    so_put(in, what, rank, (so_coding)coding, p + text, n - text);
}

static void picture_frame(so_in *in, bool old, so_flow at, u64 raw_end, const u8 *p, size_t n) {
    if (n < 6 || p[0] > SO_UTF8) return;
    size_t i = old ? 4 : 1 + behind(text_end(p + 1, n - 1, SO_LATIN), n - 1, SO_LATIN);
    if (i + 1 >= n || (old ? !memcmp(p + 1, "-->", 3) : !memcmp(p + 1, "-->", 4))) return; // the picture is only a link
    u32 type = p[i++];
    i += behind(text_end(p + i, n - i, p[0]), n - i, p[0]);
    if (i < n && so_flow_skip(&at, i) && raw_end > at.at) so_put_picture(in, type, &at, raw_end - at.at, 0);
}

u64 so_id3v2(so_in *in, u64 at) {
    static const struct { char id[5], old[4]; u8 what, rank; } frames[] = {
        { "TIT2", "TT2", SO_TITLE, 0 }, { "TPE1", "TP1", SO_ARTIST, 0 }, { "TALB", "TAL", SO_ALBUM, 0 }, { "TPE2", "TP2", SO_ALBUM_ARTIST, 0 },
        { "TRCK", "TRK", SO_TRACK, 0 }, { "TPOS", "TPA", SO_DISC, 0 }, { "TCON", "TCO", SO_GENRE, 0 }, { "TCOM", "TCM", SO_COMPOSER, 0 },
        { "TPUB", "TPB", SO_LABEL, 0 }, { "TDRC", "", SO_DATE, 0 }, { "TYER", "TYE", SO_DATE, 1 }, { "TDRL", "", SO_DATE, 2 },
        { "TDOR", "", SO_FIRST_DATE, 0 }, { "TORY", "TOR", SO_FIRST_DATE, 1 }, { "TCMP", "TCP", SO_COMPILATION, 0 }, { "TSOP", "TSP", SO_SORT_ARTIST, 0 },
        { "TSO2", "TS2", SO_SORT_ALBUM_ARTIST, 0 }, { "TSOA", "TSA", SO_SORT_ALBUM, 0 }, { "TSOT", "TST", SO_SORT_TITLE, 0 }, { "TXXX", "TXX", SO_WHATS, 0 },
        { "COMM", "COM", SO_WHATS, 0 }, { "USLT", "ULT", SO_WHATS, 0 }, { "SYLT", "SLT", SO_WHATS, 0 }, { "UFID", "UFI", SO_WHATS, 0 },
        { "RVA2", "", SO_WHATS, 0 }, { "APIC", "PIC", SO_WHATS + 1, 0 }
    };
    const u8 *h = so_get(in, at, 10);
    if (!h || memcmp(h, "ID3", 3) || h[3] < 2 || h[3] > 4 || (h[6] | h[7] | h[8] | h[9]) & 128) return at;
    u32 version = h[3], flags = h[5], size = synchsafe(h + 6);
    u64 end = at + 10 + size, after = end + (version == 4 && flags & 0x10 ? 10 : 0);
    so_flow f = { .in = in, .at = at + 10, .left = size, .kind = version < 4 && flags & 0x80 ? SO_UNSYNC : SO_PLAIN };
    if (version == 2 && flags & 0x40) return after; // version 2.2 has a flag for compression but never defined it
    u8 kind = in->kind;
    for (u32 i = 0; i < in->values; i++) if (in->value[i].rank < 4) kind = MORE_ID3; // the first tag wins over later ones
    in->kind = kind;
    if (version > 2 && flags & 0x40) { // the extended header; some files set the flag without having one
        so_flow start = f;
        if ((h = so_flow_get(&f, 4)) && !frame_name(h, 4)) so_flow_skip(&f, version == 3 ? so_b32(h) : SO_MAX(synchsafe(h), 4u) - 4);
        else f = start;
    }
    bool plain_sizes = false, sure = version != 4; // old iTunes versions wrote version 2.4 sizes as plain numbers, as in 2.3
    u32 header = version == 2 ? 6 : 10;
    while ((h = so_flow_get(&f, header)) && h[0]) {
        u8 id[4] = { h[0], h[1], h[2], version == 2 ? 0 : h[3] }, how = version == 2 ? 0 : h[9];
        bool old = version == 2 || !id[3] || id[3] == ' '; // names of version 2.2 also occur in later versions
        if (!frame_name(id, old ? 3 : 4)) break;
        u32 n = version == 2 ? so_b24(h + 3) : so_b32(h + 4), safe = version == 2 ? 0 : synchsafe(h + 4);
        if (version == 4 && n != safe) {
            bool high = (n & 0x80808080u) != 0;
            if (!sure && !high && f.left != safe) { // which size leads to another frame, or to the end of the tag?
                bool fits[2] = { false, false };
                for (int k = 0; k < 2 && !fits[0]; k++) {
                    u32 to = k ? n : safe;
                    const u8 *p = to < f.left ? so_get(in, f.at + to, 4) : NULL;
                    fits[k] = to == f.left || (p && (!p[0] || frame_name(p, 4)));
                }
                plain_sizes = !fits[0] && fits[1];
                sure = true;
            }
            if (!plain_sizes && !high) n = safe;
        }
        if (n > f.left && f.kind == SO_PLAIN) { if (n - f.left > n / 2) break; n = (u32)f.left; }
        u32 what = SO_NOTHING, rank = 0;
        for (u32 i = 0; i < SO_LEN(frames) && what == SO_NOTHING; i++) if (old ? !memcmp(frames[i].old, id, 3) && id[0] : so_is(id, frames[i].id)) {
            what = frames[i].what;
            rank = frames[i].rank;
            memcpy(id, frames[i].id, 4);
        }
        // Extra bytes between the header and the content; `closed` means compressed or encrypted.
        bool unsync = version == 4 && (how & 2 || flags & 0x80), closed = version == 3 ? how & 0xc0 : version == 4 && how & 0x0c;
        u32 skip = version == 3 ? (how & 0x20 ? 1 : 0) : version == 4 ? (how & 0x40 ? 1 : 0) + (how & 1 ? 4 : 0) : 0;
        if (closed || what == SO_NOTHING || n <= skip) { so_flow_skip(&f, n); continue; }
        so_flow_skip(&f, skip);
        n -= skip;
        so_flow b = f, start;
        if (unsync) b = (so_flow){ .in = in, .at = f.at, .left = n, .kind = SO_UNSYNC };
        start = b;
        const u8 *p;
        size_t some = so_flow_some(&b, SO_MIN(n, what > SO_WHATS ? 1024u : what == SO_WHATS && (id[0] == 'U' || id[0] == 'S') ? 1u << 20 : 1u << 16), &p);
        if (some && what > SO_WHATS) {
            // A picture is stored as a range of the file. With unsynchronisation, where it ends is known only after the
            // skip.
            u8 first[1024];
            memcpy(first, p, some);
            so_flow_skip(&f, n);
            picture_frame(in, version == 2 || old, start, unsync ? start.at + n : f.at, first, some);
            continue;
        }
        if (some > 1 && what == SO_WHATS) special_frame(in, id, p, some);
        else if (some > 1 && p[0] <= SO_UTF8) so_put(in, what, rank, (so_coding)p[0], p + 1, some - 1);
        if (unsync || f.kind == SO_PLAIN) so_flow_skip(&f, n);
        else { f = b; so_flow_skip(&f, n - some); }
    }
    return after;
}

// ---- After the music ----
static void ape_items(so_in *in, u64 at, u64 end, u32 count, bool utf8) {
    so_flow f = { .in = in, .at = at, .left = end - at };
    const u8 *h;
    for (; count && (h = so_flow_get(&f, 8)); count--) {
        u32 size = so_l32(h), type = so_l32(h + 4) >> 1 & 3, name = 0, rank = 0;
        const u8 *p;
        size_t n = so_some(in, f.at, (size_t)SO_MIN(f.left, (u64)256), &p);
        while (name < n && p[name]) name++;
        if (name == n) return;
        u32 what = so_what(p, name, &rank);
        bool cover = name > 11; // compared without case: TagLib writes it in capitals
        for (u32 i = 0; cover && i < 11; i++) cover = (p[i] | 32) == "cover art ("[i];
        bool front = cover && (p[11] | 32) == 'f';
        so_flow_skip(&f, name + 1);
        if (size > f.left) return;
        if (cover && type == 1) { // a file name, a zero, the picture itself
            so_flow b = f;
            n = so_some(in, f.at, SO_MIN(size, 512u), &p);
            size_t from = text_end(p, n, SO_LATIN) + 1;
            if (from < n) { so_flow_skip(&b, from); so_put_picture(in, front ? 3 : 0, &b, size - from, 0); }
            so_flow_skip(&f, size);
        } else so_put_flow(in, type ? SO_NOTHING : what, rank, utf8 ? SO_UTF8 : SO_LATIN, &f, size);
    }
}

static void lyrics3(so_in *in, u64 at, u64 end) { // version 2.00: fields of three letters, a size of five digits, and the text
    so_flow f = { .in = in, .at = at, .left = end - at };
    const u8 *h;
    while ((h = so_flow_get(&f, 8))) {
        u32 size = 0, what = !memcmp(h, "LYR", 3) ? SO_LYRICS : !memcmp(h, "ETT", 3) ? SO_TITLE : !memcmp(h, "EAR", 3) ? SO_ARTIST
            : !memcmp(h, "EAL", 3) ? SO_ALBUM : SO_NOTHING;
        for (int i = 3; i < 8; i++) { if (h[i] < '0' || h[i] > '9') return; size = size * 10 + h[i] - '0'; }
        so_put_flow(in, what, 0, SO_LATIN, &f, size);
    }
}

u64 so_tail(so_in *in, u64 from, u64 end) {
    const u8 *p;
    if (end > from) so_some(in, end - SO_MIN(end - from, (u64)4096), 4096, &p); // one read that usually covers all of them
    for (int k = 0; k < 6; k++) {
        if (end - from >= 128 && (p = so_get(in, end - 128, 128)) && !memcmp(p, "TAG", 3)) {
            in->kind = ID3V1;
            static const struct { u8 at, size, what; } parts[] = {
                { 3, 30, SO_TITLE }, { 33, 30, SO_ARTIST }, { 63, 30, SO_ALBUM }, { 93, 4, SO_DATE }, { 97, 30, SO_COMMENT }
            };
            for (u32 i = 0; i < SO_LEN(parts); i++) so_put(in, parts[i].what, 0, SO_LATIN, p + parts[i].at, text_end(p + parts[i].at, parts[i].size, SO_LATIN));
            if (!p[125] && p[126]) so_put_number(in, SO_TRACK, p[126], 0);
            const char *genre = so_genre_name(p[127]);
            if (genre) so_put(in, SO_GENRE, 0, SO_UTF8, genre, strlen(genre));
            end -= 128;
        } else if (end - from >= 32 && (p = so_get(in, end - 32, 32)) && !memcmp(p, "APETAGEX", 8)) {
            u32 version = so_l32(p + 8), size = so_l32(p + 12), count = so_l32(p + 16), flags = so_l32(p + 20);
            if (size < 32 || size > end - from || flags & 1u << 29) return end;
            in->kind = APE;
            so_some(in, end - size - SO_MIN(end - size - from, (u64)160), 160, &p); // also loads the end of a tag before this one
            ape_items(in, end - size, end - 32, count, version >= 2000);
            end -= size;
            if (flags & 1u << 31) end -= SO_MIN(end - from, (u64)32);
        } else if (end - from >= 26 && (p = so_get(in, end - 15, 15)) && !memcmp(p + 6, "LYRICS200", 9)) {
            u32 size = 0;
            for (int i = 0; i < 6; i++) size = size * 10 + (p[i] - '0') % 10u;
            if (size < 11 || size + 15 > end - from) return end;
            in->kind = LYRICS3;
            lyrics3(in, end - 15 - size + 11, end - 15);
            end -= 15 + size;
        } else if (end - from >= 20 && (p = so_get(in, end - 10, 10)) && !memcmp(p, "3DI", 3) && !((p[6] | p[7] | p[8] | p[9]) & 128)) {
            u32 size = synchsafe(p + 6) + 20;
            if (size > end - from) return end;
            in->kind = MORE_ID3;
            if (so_id3v2(in, end - size) != end) return end;
            end -= size;
        } else break;
    }
    return end;
}

// iTunSMPB looks like " 00000000 00000840 000001CA 00000000003F31F6 ...": hexadecimal numbers. The first is unused,
// then come the padding at the start, the padding at the end and the length of the music, in samples.
u64 so_smpb(const so_in *in, u64 all, u64 off) {
    for (u32 i = 0; i < in->values; i++) if (in->value[i].what == SO_SMPB) {
        u64 v[4] = { 0 };
        const char *p = in->text + in->value[i].at, *end = p + in->value[i].size;
        for (int k = 0; k < 4; k++) {
            while (p < end && *p == ' ') p++;
            for (; p < end && *p != ' '; p++) {
                u32 c = (u8)*p, d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 16;
                if (d == 16 || v[k] >> 40) return 0;
                v[k] = v[k] << 4 | d;
            }
        }
        u64 sum = v[1] + v[2] + v[3];
        if (v[3] && v[1] <= 16384 && v[2] < 1 << 20 && (sum > all ? sum - all : all - sum) <= off) return v[3];
    }
    return 0;
}
