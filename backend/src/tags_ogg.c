// FLAC files, and Ogg files with Vorbis, Opus, FLAC or Speex inside. Both use Vorbis comments.
#include "tags_in.h"

// ---- FLAC ----
u64 so_flac_info(so_in *in, const u8 *info) {
    u64 v = so_b64(info + 10);
    so_format(in, SOTTO_CODEC_FLAC, (u32)(v >> 44), (u32)(v >> 36 & 31) + 1, (u32)(v >> 41 & 7) + 1, true);
    return v & 0xfffffffffu;
}

static void read_picture(so_in *in, so_flow f) {
    const u8 *p = so_flow_get(&f, 8);
    if (!p) return;
    u32 type = so_b32(p), kind = so_b32(p + 4);
    bool link = kind == 3 && (p = so_flow_get(&f, 3)) && !memcmp(p, "-->", 3);
    if (link || (kind != 3 && !so_flow_skip(&f, kind)) || !(p = so_flow_get(&f, 4)) || !so_flow_skip(&f, so_b32(p)) || !(p = so_flow_get(&f, 20))) return;
    u32 size = so_b32(p + 16);
    so_put_picture(in, type, &f, f.kind == SO_PLAIN ? SO_MIN((u64)size, f.left) : size, 0);
}

// Reads the Vorbis comments. The value of the last comment is not skipped, because nothing behind it matters: a cover
// there costs no reading. Returns the size of that comment, or 0 when none was left unread. The flow stands at its
// start.
static u64 read_comments(so_in *in, so_flow *f) {
    const u8 *p = so_flow_get(f, 4);
    if (!p || !so_flow_skip(f, so_l32(p)) || !(p = so_flow_get(f, 4))) return 0;
    for (u32 left = SO_MIN(so_l32(p), 10000u); left && (p = so_flow_get(f, 4)); left--) {
        u32 size = so_l32(p), name = 0, rank = 0;
        so_flow start = *f, value = start;
        size_t n = so_flow_some(f, SO_MIN(size, 64u), &p);
        while (name < n && p[name] != '=') name++;
        if (name < n) {
            u32 what = so_what(p, name, &rank);
            bool block = name == 22 && (p[0] | 32) == 'm' && (p[21] | 32) == 'e'; // METADATA_BLOCK_PICTURE
            bool cover = name == 8 && (p[0] | 32) == 'c' && (p[5] | 32) == 'a' && (p[7] | 32) == 't'; // COVERART
            if (block || cover) {
                u8 type[8] = { 0 };
                if (block && n >= name + 9u) { memcpy(type, p + name + 1, 8); so_from_base64(type, 8); }
                if (so_flow_skip(&value, name + 1)) so_put_picture(in, type[3], &value, size - name - 1, SO_PICTURE_BASE64 | (block ? SO_PICTURE_BLOCK : 0));
            } else if (what != SO_NOTHING && n == size) so_put(in, what, rank, SO_UTF8, p + name + 1, size - name - 1);
            else if (what != SO_NOTHING && so_flow_skip(&value, name + 1)) so_put_flow(in, what, rank, SO_UTF8, &value, size - name - 1);
        }
        *f = start;
        if (left == 1) return size; // nothing behind it matters
        if (!so_flow_skip(f, size)) break;
    }
    return 0;
}

// The length of a file that does not state it, as when it was written to a pipe. The last frames tell, because each one
// has its number. Two consecutive frames that agree are trusted; otherwise the last valid frame is used.
static u64 count_flac(so_in *in, u64 at, u32 block) {
    u64 end = in->file->size, first = 0, last = 0, sure = 0;
    for (u64 size = 1 << 16; !sure && size <= 1 << 20; size *= 4) {
        const u8 *p;
        size_t n = so_some(in, end - SO_MIN(size, end - at), (size_t)SO_MIN(size, end - at), &p);
        last = 0;
        for (size_t i = 0; i + 16 <= n; i++) {
            if (p[i] != 0xff || (p[i + 1] & 0xfe) != 0xf8 || p[i + 3] & 1) continue;
            u32 length = p[i + 2] >> 4, rate = p[i + 2] & 15, crc = 0;
            const char *c = (const char *)p + i + 4;
            // The number is coded like UTF-8, extended to 36 bits. more: the bytes after the first one.
            u32 more = p[i + 4] < 0x80 ? 0 : (u32)__builtin_clz(~((u32)p[i + 4] << 24)) - 1;
            if (!length || rate == 15 || more > 6 || (p[i + 4] >= 0x80 && !more)) continue;
            u64 number = more ? (u8)*c & (0x3fu >> more) : (u8)*c;
            for (u32 k = 1; k <= more; k++) number = number << 6 | ((u8)c[k] & 63);
            const u8 *q = (const u8 *)c + more + 1;
            u32 samples = length == 1 ? 192 : length < 6 ? 144u << length : length == 6 ? *q + 1u : length == 7 ? so_b16(q) + 1u : 1u << length;
            q += (length == 6) + (length == 7) * 2 + (rate == 12) + (rate == 13 || rate == 14) * 2;
            if (q >= p + n) break;
            for (const u8 *b = p + i; b < q; b++) { crc ^= *b; for (int k = 0; k < 8; k++) crc = (crc << 1 ^ (crc & 128 ? 7 : 0)) & 255; }
            if (crc != *q) continue;
            first = p[i + 1] & 1 ? number : number * block;
            if (last && first == last) sure = first + samples; // continues the frame before
            last = first + samples;
        }
        if (size >= end - at) break;
    }
    return sure ? sure : last;
}

bool so_flac(so_in *in, u64 at) {
    u64 start = at, samples = 0;
    u32 block = 0;
    bool info = false, comments = false;
    const u8 *h;
    at += 4;
    for (bool last = false; !last && (h = so_get(in, at, 4));) {
        u32 type = h[0] & 127, size = so_b24(h + 1);
        so_flow f = { .in = in, .at = at + 4, .left = size };
        last = h[0] >> 7;
        if (type == 0) { // STREAMINFO occurs once: a second one means a damaged file
            if (info || !(h = so_get(in, at + 4, 34))) break;
            samples = so_flac_info(in, h);
            block = so_b16(h + 2);
            info = true;
        } else if (type == 4) { read_comments(in, &f); comments = true; }
        else if (type == 6) read_picture(in, f);
        else if (type == 127) break;
        at += 4 + (u64)size;
        if (info && comments && in->picture_rank == 1) break; // nothing more to find
    }
    if (!info) return false;
    u64 end = in->file->size;
    in->sound = end - SO_MIN(at, end);
    if (!comments) in->sound -= end - so_tail(in, SO_MIN(at, end), end);
    so_length(in, samples ? samples : count_flac(in, start, block), 0, true);
    return true;
}

// ---- Ogg ----
// An Ogg file consists of pages of up to 65,307 bytes. A lacing table at the start of a page divides its body into
// packets. A packet may continue on the next page.
typedef struct page { u64 at, body, end; i64 time; u32 serial, number; u8 flags, laces; const u8 *table; } page;

static bool page_here(const u8 *p, size_t n, u64 at, page *g) {
    if (n < 27 || !so_is(p, "OggS") || p[4] || p[5] > 7 || n < 27u + p[26]) return false;
    *g = (page){ .at = at, .body = at + 27 + p[26], .time = (i64)so_l64(p + 6), .serial = so_l32(p + 14), .number = so_l32(p + 18), .flags = p[5],
        .laces = p[26], .table = p + 27 };
    g->end = g->body;
    for (u32 i = 0; i < g->laces; i++) g->end += g->table[i];
    return true;
}

static bool page_at(so_in *in, u64 at, page *g) {
    const u8 *p;
    size_t n = so_some(in, at, 27 + 255, &p);
    return page_here(p, n, at, g);
}

// The first page that starts at `from` or later. Looks no farther than a page can be long.
static bool page_from(so_in *in, u64 from, u64 end, page *g) {
    end = SO_MIN(end, from + 66000);
    for (u64 at = from; at < end;) {
        const u8 *p, *o;
        size_t n = so_some(in, at, (size_t)SO_MIN(end - at, (u64)8192), &p), i = 0;
        for (; i + 27 <= n && (o = memchr(p + i, 'O', n - 26 - i)); i++) {
            i = (size_t)(o - p);
            if (page_here(o, n - i, at + i, g) || (so_is(o, "OggS") && page_at(in, at + i, g))) return true;
            if (so_is(o, "OggS")) so_some(in, at, n, &p); // page_at may have moved the window
        }
        if (n < 8192) return false;
        at += n - 26;
    }
    return false;
}

static void part(so_flow *f, const u8 *table) { // the piece of one packet that starts at entry f->lace of the table
    f->left = 0;
    f->ends = false;
    while (f->lace < f->laces && !f->ends) { u8 n = table[f->lace++]; f->left += n; f->ends = n < 255; }
}

static bool open_page(so_flow *f, u64 at, bool continued) {
    page g;
    do {
        if (!page_at(f->in, at, &g)) return false;
        at = g.end;
    } while (g.serial != f->serial || !g.laces);
    f->page = g.at;
    f->next = g.end;
    f->at = g.body;
    f->laces = g.laces;
    f->lace = 0;
    if (continued != (g.flags & 1)) return false;
    part(f, g.table);
    return true;
}

bool so_page_turn(so_flow *f) { return !f->ends && open_page(f, f->next, true); }

bool so_page_at(so_flow *f) {
    page g;
    if (!page_at(f->in, f->page, &g)) return false;
    u64 at = f->at, from = g.body;
    f->serial = g.serial;
    f->next = g.end;
    f->laces = g.laces;
    f->lace = 0;
    while (f->lace < f->laces) {
        part(f, g.table);
        if (at >= from && at - from < f->left) { f->left -= at - from; return true; }
        from += f->left;
    }
    return false;
}

static bool next_packet(so_flow *f) {
    page g;
    while (!f->ends) if (!so_page_turn(f)) return false;
    if (f->lace == f->laces) return open_page(f, f->next, false);
    if (!page_at(f->in, f->page, &g)) return false;
    f->at += f->left;
    part(f, g.table);
    return true;
}

// Follows a packet to its last page. The limit is for damaged files.
static void to_end(so_flow *f) { for (int k = 0; k < 64 && !f->ends && so_page_turn(f); k++) {} }

// The last page before `end` that has a time. serial NULL: of any stream.
static bool last_page(so_in *in, u64 from, u64 end, const u32 *serial, page *g) {
    for (u64 size = 1 << 14, before = 0; before < end - from && size <= 1 << 20; size *= 4) {
        const u8 *p;
        page one;
        bool found = false;
        before = SO_MIN(size, end - from);
        so_some(in, end - before, (size_t)before, &p); // in one read
        for (u64 at = end - before; page_from(in, at, end, &one); at = one.end) if (one.time != -1 && (!serial || one.serial == *serial)) {
            *g = one;
            found = true;
        }
        if (found) return true;
    }
    return false;
}

// Opens the music stream among those that start at `at` and fills in the format. told: samples at the start that are
// not music; clock: units per second of page times; samples: the length, 0 when the stream does not state it.
static bool open_stream(so_in *in, so_flow *f, u64 at, u32 *told, u32 *clock, u64 *samples) {
    page g;
    const u8 *p;
    u64 mine = 0;
    *told = 0;
    *samples = 0;
    for (int k = 0; k < 16 && page_at(in, at, &g) && g.flags & 2; k++, at = g.end) { // a film, for example, has several streams
        size_t n = so_some(in, g.body, (size_t)SO_MIN(g.end - g.body, (u64)80), &p);
        if (n > 7 && (!memcmp(p, "\x80theora", 7) || !memcmp(p, "OVP80", 5))) in->out->video = true;
        if (mine) continue;
        *f = (so_flow){ .in = in, .kind = SO_PAGES, .serial = g.serial };
        if (n >= 30 && !memcmp(p, "\x01vorbis", 7)) so_format(in, SOTTO_CODEC_VORBIS, so_l32(p + 12), 0, p[11], false);
        else if (n >= 19 && !memcmp(p, "OpusHead", 8)) *told = so_opus_head(in, p, n);
        else if (n >= 51 && !memcmp(p, "\x7f" "FLAC", 5)) *samples = so_flac_info(in, p + 17);
        else if (n >= 52 && !memcmp(p, "Speex   ", 8)) so_format(in, SOTTO_CODEC_OTHER, so_l32(p + 36), 0, so_l32(p + 48), false);
        else continue;
        *clock = in->out->format.rate;
        mine = g.at + 1;
    }
    return mine && open_page(f, mine - 1, false);
}

u32 so_opus_head(so_in *in, const u8 *head, size_t size) {
    if (size < 19) return 0;
    so_format(in, SOTTO_CODEC_OPUS, 48000, 0, head[9], false);
    return so_l16(head + 10);
}

// Where the stream that starts at `at` ends and the next one begins, for streams with the same serial number, as in
// files made by FFmpeg. Only a walk through every page finds it.
static u64 walk_to_end(so_in *in, u64 at, u64 end) {
    page g;
    bool music = false;
    for (; at < end && page_at(in, at, &g) && !(music && g.flags & 2); at = g.end) music |= !(g.flags & 2);
    return SO_MIN(at, end);
}

// The same for streams with different serial numbers. The pages of one stream stand together, so a binary search finds
// the end.
static u64 link_end(so_in *in, u64 at, u64 end, u32 serial) {
    page g;
    for (u64 high = end; at < high;) { // pages before `at` belong to this stream, those from `high` on to the next, whose first known page is at `end`
        u64 middle = high - at > 1 << 16 ? at + (high - at) / 2 : at;
        bool found = page_from(in, middle, end, &g);
        if (found && g.serial == serial) at = SO_MIN(g.end, end);
        else {
            if (found) end = g.at;
            if (middle == at) break;
            high = middle;
        }
    }
    return end;
}

// Whether the file has fewer pages than its size suggests. Then several streams with the same serial number follow each
// other, and each counts its pages from 0. The largest page near the end shows how much a page may hold. If that
// suggests too few pages, the middle of the file is checked too.
static bool too_few_pages(so_in *in, const page *first, const page *last) {
    if (last->at <= first->at || last->number <= first->number) return last->at > first->at;
    u64 at = first->at, largest = last->end - last->at, bytes = last->at - at, pages = last->number - first->number;
    page g;
    for (u32 k = 0; k < 2; k++) {
        u64 from = k ? at + bytes / 2 : SO_MAX(in->window.at, at), stop = k ? from + 16384 : last->at;
        for (; from < stop && page_from(in, from, last->at, &g); from = g.end) largest = SO_MAX(largest, g.end - g.at);
        if (bytes / pages <= largest * 13 / 10) return false;
    }
    return true;
}

bool so_ogg(so_in *in, u64 at) {
    so_flow f;
    page g;
    const u8 *p;
    u32 told, clock;
    u64 samples, end = in->file->size, rest = 0; // rest: unread bytes of the headers after f
    if (!open_stream(in, &f, at, &told, &clock, &samples)) return false;
    u32 serial = f.serial, codec = in->out->format.codec;
    if (codec == SOTTO_CODEC_FLAC) {
        for (int k = 0; k < 64 && next_packet(&f) && (p = so_flow_get(&f, 4)); k++) {
            u32 type = p[0];
            rest = so_b24(p + 1);
            if ((type & 127) == 4) rest = read_comments(in, &f);
            else if ((type & 127) == 6) read_picture(in, f);
            if (type & 128 || type == 127) break;
        }
    } else if (next_packet(&f)) {
        u32 skip = codec == SOTTO_CODEC_VORBIS ? 7 : codec == SOTTO_CODEC_OPUS ? 8 : 0;
        if (!skip || ((p = so_flow_get(&f, skip)) && (!memcmp(p, "\x03vorbis", skip) || !memcmp(p, "OpusTags", skip)))) rest = read_comments(in, &f);
    }
    // The music starts on the page after the comments, and with Vorbis after the codebooks. When a large cover is still
    // unread, its end is only estimated instead of following it page by page.
    so_flow books = f;
    if (rest < 16384) {
        to_end(&books);
        if (codec == SOTTO_CODEC_VORBIS && books.ends && next_packet(&books)) to_end(&books);
        in->sound = end - SO_MIN(books.next, end);
    } else in->sound = end - SO_MIN(f.at + rest + rest / 255, end);
    if (samples) { so_length(in, samples, 0, true); return true; }

    // A stream cut out of a longer one does not start at 0. The first page with music shows it, but is only checked if
    // it is already in memory.
    u64 start = 0;
    page first;
    if (!page_at(in, f.page, &first)) return true;
    for (u64 next = first.at; !start && next >= in->window.at && next + 282 <= in->window.at + in->window.have && page_at(in, next, &g); next = g.end) {
        if (g.serial != serial || g.time <= 0) continue;
        if ((u64)g.time > 20ull * clock) start = (u64)g.time;
        break;
    }
    if (!last_page(in, at, end, NULL, &g)) return true;
    page own, next_one;
    if (g.serial != serial && last_page(in, end - SO_MIN(end - at, (u64)1 << 18), end, &serial, &own) && page_at(in, own.end, &next_one)
        && !(next_one.flags & 2)) g = own; // the streams are interleaved, not chained
    bool chain = g.serial != serial;
    if (!chain && !in->out->video) chain = too_few_pages(in, &first, &g);
    if (chain) { // chained streams: the length is the sum of all
        sotto_format format = in->out->format;
        u64 sum = 0, from = at;
        bool whole = false;
        for (int k = 0; k < 256; k++) {
            u64 stop = g.serial == serial ? walk_to_end(in, from, end) : link_end(in, from, end, f.serial), one;
            if (last_page(in, from, stop, &f.serial, &own) && own.time > (i64)told) {
                one = (u64)own.time - told;
                if (one < 1ull << 40 && clock) sum += clock == format.rate ? one : one * format.rate / clock;
            }
            from = stop;
            whole = from >= end;
            if (whole || !open_stream(in, &f, from, &told, &clock, &samples)) break;
        }
        in->out->format = format;
        so_length(in, sum, 0, whole);
        return true;
    }
    if (g.time > (i64)(start + told)) {
        so_length(in, (u64)g.time - start - (start ? 0 : told), clock, !start);
        in->held = (u64)g.time - start;
        // Subtracts the page headers: a table byte for every 255 bytes, half a byte more for each packet, and 27 bytes
        // for each page. There is at least one page a second.
        if (clock) in->sound -= in->sound / 256 + SO_MIN(in->held / clock * 52, in->sound / 8);
    }
    return true;
}
