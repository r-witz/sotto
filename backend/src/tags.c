// Reads the file through a small window, picks the parser of the format, and turns the values the parsers found into
// so_tags. The parsers themselves are in the other tags_*.c files.
#include "tags_in.h"
#include <math.h>
#include <stdio.h>

// ---- The file ----
// The sizes of the first read, of a normal one and of the largest one, and the limit for all text of a file together.
enum { FIRST = 16384, STEP = 4096, MOST_STEP = 65536, MOST_TEXT = 1 << 23 };

static bool holds(const so_window *w, u64 at, size_t size) { return at >= w->at && at - w->at <= w->have && w->have - (size_t)(at - w->at) >= size; }

// Moves the window to `at` and fills it with at least `size` bytes, or with what the file has. A jump costs one small
// read; reading on in order takes larger and larger steps.
static void fill(so_in *in, u64 at, size_t size) {
    so_window *w = &in->window;
    size_t keep = 0, step = w->have || in->other.have ? STEP : FIRST;
    if (w->have && at >= w->at && at - w->at <= w->have + MOST_STEP / 4) {
        step = SO_MIN(SO_MAX(w->have * 2, (size_t)STEP), (size_t)MOST_STEP);
        if (at - w->at < w->have) {
            keep = w->have - (size_t)(at - w->at);
            memmove(w->p, w->p + (at - w->at), keep);
        }
    }
    w->at = at;
    w->have = keep;
    u64 end = (SO_MAX(at + size, at + keep + step) + STEP - 1) / STEP * STEP; // end on a multiple of STEP
    size_t want = (size_t)(SO_MIN(end, in->file->size) - at);
    if (!in->reads_left || in->bytes_left < want - keep) { in->reads_left = 0; return; }
    in->reads_left--;
    in->bytes_left -= want - keep;
    if (want > w->room) {
        u8 *p = so_resize(w->p, want, 1);
        if (!p) { in->problem = SOTTO_NO_MEMORY; return; }
        w->p = p;
        w->room = want;
    }
    while (w->have < want) {
        i64 n = in->file->read(in->file->user, at + w->have, w->p + w->have, want - w->have);
        if (n < 0) { in->problem = n < INT32_MIN ? SOTTO_BAD_FILE : (i32)n; return; }
        if (!n) return;
        w->have += SO_MIN((u64)n, want - w->have);
    }
}

size_t so_some(so_in *in, u64 at, size_t most, const u8 **out) {
    so_window *w = &in->window;
    *out = (const u8 *)"";
    if (in->problem || at >= in->file->size) return 0;
    most = (size_t)SO_MIN((u64)most, in->file->size - at);
    if (!holds(w, at, most)) {
        if (w->have && (at < w->at || at - w->at > w->have + MOST_STEP / 4)) { // a jump: the previous window may cover it
            so_window was = *w;
            *w = in->other;
            in->other = was;
        }
        if (!holds(w, at, most)) fill(in, at, most);
    }
    if (in->problem || !holds(w, at, 1)) return 0;
    *out = w->p + (at - w->at);
    return SO_MIN(most, w->have - (size_t)(at - w->at));
}

const u8 *so_get(so_in *in, u64 at, size_t size) {
    const u8 *p;
    return so_some(in, at, size, &p) == size ? p : NULL;
}

size_t so_flow_some(so_flow *f, size_t most, const u8 **out) {
    so_in *in = f->in;
    if (f->kind == SO_PLAIN || (f->kind == SO_PAGES && most <= f->left)) {
        size_t n = so_some(in, f->at, (size_t)SO_MIN((u64)most, f->left), out);
        f->at += n;
        f->left -= n;
        return n;
    }
    *out = (const u8 *)"";
    if (most > in->copy_room) {
        u8 *p = so_resize(in->copy, most, 1);
        if (!p) return in->problem = SOTTO_NO_MEMORY, 0;
        in->copy = p;
        in->copy_room = most;
    }
    size_t have = 0;
    while (have < most && (f->left || (f->kind == SO_PAGES && so_page_turn(f)))) {
        const u8 *p;
        size_t n = so_some(in, f->at, (size_t)SO_MIN(SO_MIN(f->left, (u64)(most - have)), (u64)STEP), &p);
        if (!n) { f->left = 0; break; }
        if (f->kind == SO_PAGES) { memcpy(in->copy + have, p, n); have += n; }
        else for (size_t i = 0; i < n; i++) {
            if (!f->escaped || p[i]) in->copy[have++] = p[i];
            f->escaped = p[i] == 0xff;
        }
        f->at += n;
        f->left -= n;
    }
    if (have) *out = in->copy;
    return have;
}

const u8 *so_flow_get(so_flow *f, size_t size) {
    const u8 *p;
    return so_flow_some(f, size, &p) == size ? p : NULL;
}

bool so_flow_skip(so_flow *f, u64 size) {
    if (f->kind != SO_UNSYNC) {
        while (size > f->left) {
            size -= f->left;
            f->left = 0;
            if (f->kind == SO_PLAIN || !so_page_turn(f)) return false;
        }
        f->at += size;
        f->left -= size;
        return true;
    }
    for (; size; size -= SO_MIN(size, (u64)STEP)) if (!so_flow_get(f, (size_t)SO_MIN(size, (u64)STEP))) return false;
    return true;
}

// ---- What was found ----
static char *text_room(so_in *in, size_t size) {
    if (in->problem || (u64)in->text_size + size > MOST_TEXT) return NULL;
    if (!so_reserve(&in->text, &in->text_room, (u64)in->text_size + size)) return in->problem = SOTTO_NO_MEMORY, NULL;
    return in->text + in->text_size;
}

static void add_value(so_in *in, u32 what, u32 rank, u32 size, bool sure) {
    if (size && in->values < 1024) {
        if (!so_reserve(&in->value, &in->value_room, (u64)in->values + 1)) { in->problem = SOTTO_NO_MEMORY; return; }
        in->value[in->values++] = (so_value){ (u8)what, (u8)(in->kind + rank), sure, in->text_size, size };
        in->text_size += size;
    }
}

void so_put(so_in *in, u32 what, u32 rank, so_coding coding, const void *bytes, size_t size) {
    const u8 *p = bytes, *end = p + size;
    if (what >= SO_WHATS) return;
    if (coding == SO_LATIN || coding == SO_UTF8) {
        while (p < end) {
            const u8 *zero = memchr(p, 0, (size_t)(end - p)), *stop = zero ? zero : end;
            char *to = text_room(in, (size_t)(stop - p));
            if (!to) return;
            memcpy(to, p, (size_t)(stop - p));
            add_value(in, what, rank, (u32)(stop - p), false);
            p = stop + 1;
        }
        return;
    }
    bool big = coding == SO_UTF16BE || (coding == SO_UTF16 && so_utf16_is_big(p, size));
    while (end - p >= 2) {
        size_t n = 0;
        while (n + 2 <= (size_t)(end - p) && (p[n] || p[n + 1])) n += 2;
        char *to = text_room(in, n / 2 * 3);
        if (!to) return;
        add_value(in, what, rank, so_from_utf16(p, n, &big, to), true);
        p += SO_MIN(n + 2, (size_t)(end - p));
    }
}

void so_put_flow(so_in *in, u32 what, u32 rank, so_coding coding, so_flow *f, u64 size) {
    size_t n = what >= SO_WHATS ? 0 : (size_t)SO_MIN(size, what == SO_LYRICS ? 1u << 20 : 1u << 16);
    const u8 *p = n ? so_flow_get(f, n) : NULL;
    if (p) so_put(in, what, rank, coding, p, n);
    so_flow_skip(f, size - n);
}

void so_put_number(so_in *in, u32 what, u32 number, u32 of) {
    char t[32];
    so_put(in, what, 0, SO_UTF8, t, (size_t)snprintf(t, sizeof t, "%u/%u", number, of));
}

void so_put_gain(so_in *in, u32 what, double value) {
    char t[64];
    if (fabs(value) < 1000) so_put(in, what, 1, SO_UTF8, t, (size_t)snprintf(t, sizeof t, "%.8f", value));
}

void so_put_picture(so_in *in, u32 type, const so_flow *at, u64 size, u32 steps) {
    so_tags *t = in->out;
    u8 rank = (u8)(type == 3 ? 1 : type == 1 || type == 2 ? 3 : 2); // the front cover, then others, then file icons (types 1 and 2)
    // Ignores a picture that is cut off by the end of the file.
    if (!size || at->at >= in->file->size || size > in->file->size - at->at || (in->picture_rank && in->picture_rank <= rank)) return;
    in->picture_rank = rank;
    t->picture_at = at->at;
    t->picture_size = size;
    t->picture_page = at->page;
    t->picture_flow = at->kind;
    t->picture_steps = (u8)steps;
    t->picture_base64 = steps & SO_PICTURE_BASE64;
}

void so_format(so_in *in, u32 codec, u32 rate, u32 bits, u32 channels, bool lossless) {
    in->out->format = (sotto_format){ .codec = codec, .rate = rate, .bits = lossless ? bits : 0, .channels = channels, .lossless = lossless };
}

bool so_wants_tail(const so_in *in) {
    u32 have = 0;
    for (u32 i = 0; i < in->values; i++) if (in->value[i].what < 32) have |= 1u << in->value[i].what;
    const u32 need = 1u << SO_TITLE | 1u << SO_ARTIST | 1u << SO_ALBUM | 1u << SO_TRACK_GAIN;
    _Static_assert(SO_WHATS <= 32, "bits");
    return (have & need) != need;
}

// ---- Names ----
u32 so_what(const void *name, size_t size, u32 *rank) {
    static const struct { char name[27]; u8 what, rank; } names[] = {
        { "TITLE", SO_TITLE, 0 }, { "ARTIST", SO_ARTIST, 0 }, { "ALBUM", SO_ALBUM, 0 }, { "ALBUMTITLE", SO_ALBUM, 0 }, { "ALBUMARTIST", SO_ALBUM_ARTIST, 0 },
        { "ALBUMPERFORMER", SO_ALBUM_ARTIST, 1 }, { "GENRE", SO_GENRE, 0 }, { "LABEL", SO_LABEL, 0 }, { "PUBLISHER", SO_LABEL, 1 },
        { "ORGANIZATION", SO_LABEL, 2 }, { "COMPOSER", SO_COMPOSER, 0 }, { "ARTISTS", SO_ARTISTS, 0 }, { "AUTHOR", SO_ARTIST, 1 },
        { "PERFORMER", SO_ARTIST, 2 }, { "ARTISTSORT", SO_SORT_ARTIST, 0 }, { "ARTISTSORTORDER", SO_SORT_ARTIST, 0 },
        { "ALBUMARTISTSORT", SO_SORT_ALBUM_ARTIST, 0 }, { "ALBUMARTISTSORTORDER", SO_SORT_ALBUM_ARTIST, 0 }, { "ALBUMSORT", SO_SORT_ALBUM, 0 },
        { "ALBUMSORTORDER", SO_SORT_ALBUM, 0 }, { "TITLESORT", SO_SORT_TITLE, 0 }, { "TITLESORTORDER", SO_SORT_TITLE, 0 },
        { "MUSICBRAINZTRACKID", SO_MB_TRACK, 0 }, { "MUSICBRAINZALBUMID", SO_MB_ALBUM, 0 }, { "MUSICBRAINZARTISTID", SO_MB_ARTIST, 0 },
        { "MUSICBRAINZALBUMARTISTID", SO_MB_ALBUM_ARTIST, 0 }, { "LYRICS", SO_LYRICS, 1 }, { "SYNCEDLYRICS", SO_LYRICS, 0 },
        { "UNSYNCEDLYRICS", SO_LYRICS, 1 }, { "UNSYNCHRONISEDLYRICS", SO_LYRICS, 1 }, { "COMMENT", SO_COMMENT, 0 }, { "DESCRIPTION", SO_COMMENT, 1 },
        { "COMMENTS", SO_COMMENT, 1 }, { "DATE", SO_DATE, 0 }, { "YEAR", SO_DATE, 1 }, { "RELEASEDATE", SO_DATE, 2 }, { "DATERELEASED", SO_DATE, 2 },
        { "DATERECORDED", SO_DATE, 3 }, { "ORIGINALDATE", SO_FIRST_DATE, 0 }, { "ORIGINALYEAR", SO_FIRST_DATE, 1 },
        { "ORIGINALRELEASEDATE", SO_FIRST_DATE, 1 }, { "ORIGINALRELEASEYEAR", SO_FIRST_DATE, 1 }, { "ORIGINALRELEASETIME", SO_FIRST_DATE, 0 },
        { "TRACK", SO_TRACK, 0 }, { "TRACKNUMBER", SO_TRACK, 0 }, { "TRACKTOTAL", SO_TRACKS, 0 }, { "TOTALTRACKS", SO_TRACKS, 0 }, { "DISC", SO_DISC, 0 },
        { "DISCNUMBER", SO_DISC, 0 }, { "PARTOFSET", SO_DISC, 0 }, { "DISCTOTAL", SO_DISCS, 0 }, { "TOTALDISCS", SO_DISCS, 0 },
        { "COMPILATION", SO_COMPILATION, 0 }, { "ISCOMPILATION", SO_COMPILATION, 0 }, { "ITUNESCOMPILATION", SO_COMPILATION, 0 },
        { "TCMP", SO_COMPILATION, 1 }, { "TDOR", SO_FIRST_DATE, 0 }, { "TORY", SO_FIRST_DATE, 1 }, { "TSO2", SO_SORT_ALBUM_ARTIST, 1 }, // from ID3, by FFmpeg
        { "SORTARTIST", SO_SORT_ARTIST, 1 }, { "SORTALBUMARTIST", SO_SORT_ALBUM_ARTIST, 1 }, { "SORTALBUM", SO_SORT_ALBUM, 1 }, // from MP4, by FFmpeg
        { "SORTNAME", SO_SORT_TITLE, 1 },
        { "REPLAYGAINTRACKGAIN", SO_TRACK_GAIN, 0 }, { "REPLAYGAINTRACKPEAK", SO_TRACK_PEAK, 0 }, { "REPLAYGAINALBUMGAIN", SO_ALBUM_GAIN, 0 },
        { "REPLAYGAINALBUMPEAK", SO_ALBUM_PEAK, 0 }, { "R128TRACKGAIN", SO_TRACK_R128, 0 }, { "R128ALBUMGAIN", SO_ALBUM_R128, 0 }, { "ITUNSMPB", SO_SMPB, 0 }
    };
    char plain[27];
    const u8 *p = name;
    size_t n = 0, i = size > 3 && (p[0] | 32) == 'w' && (p[1] | 32) == 'm' && p[2] == '/' ? 3 : 0;
    for (; i < size; i++) {
        u8 c = p[i];
        if (c == ' ' || c == '_' || c == '-' || c == '/') continue;
        if (n == sizeof plain - 1) return SO_NOTHING;
        plain[n++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    if (n > 6 && p[6] == '-' && !memcmp(plain, "LYRICS", 6)) n = 6; // "lyrics-eng", which FFmpeg makes from ID3
    plain[n] = 0;
    for (i = 0; i < SO_LEN(names); i++) if (names[i].name[0] == plain[0] && !memcmp(names[i].name, plain, n + 1)) 
        // "ALBUM ARTIST" next to "ALBUMARTIST" is a duplicate or an outdated value, not a second artist: rank it lower.
        return *rank = names[i].rank + (names[i].what == SO_ALBUM_ARTIST && memchr(name, ' ', size) ? 1 : 0), names[i].what;
    return SO_NOTHING;
}

// ---- The result ----
typedef struct answer {
    so_in *in;
    char *text; u32 size, room;
    u32 start, count; struct { u32 at, size; } part[64]; // of the current field
} answer;

// Converts text that is not Unicode to UTF-8. All such text of a file is assumed to share one encoding, because a
// longer sample gives a better guess.
static void convert_old_text(so_in *in) {
    u8 all[2048];
    size_t n = 0;
    for (u32 i = 0; i < in->values && n < sizeof all; i++) {
        const so_value *v = &in->value[i];
        const u8 *p = (const u8 *)in->text + v->at;
        if (v->sure || so_utf8_check(p, v->size) >= 0) continue;
        size_t size = SO_MIN((size_t)v->size, sizeof all - n - 1);
        memcpy(all + n, p, size);
        n += size;
        all[n++] = '\n';
    }
    if (!n) return;
    so_code_page page = so_guess_page(all, n);
    for (u32 i = 0; i < in->values; i++) {
        so_value *v = &in->value[i];
        int utf8 = v->sure ? 0 : so_utf8_check((const u8 *)in->text + v->at, v->size);
        if (utf8 == 0 || utf8 == 2 || (utf8 == 1 && page < SO_SHIFT_JIS)) continue;
        char *to = text_room(in, (size_t)v->size * 3);
        if (!to) return;
        v->size = (u32)so_from_page(page, (const u8 *)in->text + v->at, v->size, to);
        v->at = in->text_size;
        in->text_size += v->size;
    }
}

// Appends one cleaned text to the current field, after the separator `between`. NULL as the separator means lyrics,
// which keep their line breaks. Skips an empty text and one the field already has.
static void add(answer *a, so_str text, const char *between) {
    if (!text.size || a->count == SO_LEN(a->part)) return;
    bool lines = !between;
    if (!so_reserve(&a->text, &a->room, (u64)a->size + text.size + 4)) { a->in->problem = SOTTO_NO_MEMORY; return; }
    u32 before = a->size;
    if (a->count) for (; *between; between++) a->text[a->size++] = *between;
    u32 at = a->size, solid = at; // solid: the end without trailing spaces
    char *to = a->text;
    for (const char *p = text.at, *end = p + text.size; p < end;) {
        const char *from = p;
        u32 c = (u8)*p;
        if (c < 0x80) p++;
        else if ((c = so_utf8_next(&p, end)) == 0xfffd && p - from == 1) continue; // an invalid byte
        if (c == 0xfeff) continue;
        if (c < 0x21 || (c >= 0x7f && c < 0xa0)) {
            if (lines && c == '\r' && p < end && *p == '\n') continue;
            bool line = lines && (c == '\n' || c == '\r');
            if (solid > at && (lines || solid == a->size)) to[a->size++] = line ? '\n' : ' ';
            continue;
        }
        while (from < p) to[a->size++] = *from++;
        solid = a->size;
    }
    a->size = solid;
    bool there = solid == at;
    for (u32 i = 0; i < a->count && !there; i++) there = a->part[i].size == solid - at && !memcmp(to + a->part[i].at, to + at, solid - at);
    if (there) { a->size = before; return; }
    a->part[a->count].at = at;
    a->part[a->count++].size = solid - at;
}

static bool same_letters(const char *a, size_t size, const char *b) { // ignores the case of ASCII letters
    for (size_t i = 0; i < size; i++) if (!b[i] || ((a[i] ^ b[i]) & ((b[i] | 32) >= 'a' && (b[i] | 32) <= 'z' ? ~32 : ~0))) return false;
    return !b[size];
}

// Adds one genre, resolving the numbers of ID3: "17", "(17)Rock", "(4)Eurodisco".
static void add_genre(answer *a, so_str t) {
    while (t.size && *t.at == ' ') { t.at++; t.size--; }
    while (t.size) {
        u32 open = *t.at == '(', i = open, number = 0;
        const char *name = NULL;
        if (t.size > 3 && !memcmp(t.at, "(RX", 3)) { name = "Remix"; i = 3; }
        else if (t.size > 3 && !memcmp(t.at, "(CR", 3)) { name = "Cover"; i = 3; }
        else {
            for (; i < t.size && i < open + 3 && t.at[i] >= '0' && t.at[i] <= '9'; i++) number = number * 10 + (u32)(t.at[i] - '0');
            if (i > open) name = so_genre_name(number);
        }
        if (!name || (open ? i >= t.size || t.at[i] != ')' : i < t.size)) break;
        add(a, so_str_of(name), "\x1f");
        t.at += i + open;
        t.size -= i + open;
    }
    if (t.size > 1 && t.at[0] == '(' && t.at[1] == '(') { t.at++; t.size--; } // ID3 escapes a name that starts with "(" as "(("
    add(a, t, "\x1f");
}

static void add_genres(answer *a, so_str t) {
    // Single genres that contain a separator.
    static const char *const one[] = { "Folk, World, & Country", "Funk / Soul", "Hip-Hop/Rap", "R&B/Soul", "Singer/Songwriter", "Pop/Rock" };
    for (u32 i = 0; i < SO_LEN(one); i++) if (same_letters(t.at, t.size, one[i])) { add(a, t, "\x1f"); return; }
    for (u32 i = 0, from = 0; i <= t.size; i++) if (i == t.size || t.at[i] == ';' || t.at[i] == '/' || t.at[i] == ',') {
        add_genre(a, (so_str){ t.at + from, i - from });
        from = i + 1;
    }
}

static void add_artists(answer *a, so_str t) { // "A; B", "A / B"; but not "AC/DC"
    for (u32 i = 0, from = 0; i <= t.size; i++) {
        u32 gap = i == t.size ? 1 : t.at[i] == ';' ? 1 : t.size - i >= 3 && !memcmp(t.at + i, " / ", 3) ? 3 : 0;
        if (!gap) continue;
        add(a, (so_str){ t.at + from, i - from }, "\x1f");
        from = i + gap;
        i = from - 1;
    }
}

// Collects the values of the best (lowest) rank for a field and returns how many there are.
static u32 best(const so_in *in, u32 what, so_str *out, u32 most) {
    u32 n = 0;
    u8 rank = 255;
    for (u32 i = 0; i < in->values; i++) if (in->value[i].what == what) {
        const so_value *v = &in->value[i];
        if (v->rank < rank) { rank = v->rank; n = 0; }
        if (v->rank == rank && n < most) out[n++] = (so_str){ in->text + v->at, v->size };
    }
    return n;
}

static double number_of(so_str t, bool *found) { // "-7.89 dB", "0,98", "+1.2e-1"
    double v = 0, unit = 1;
    u32 i = 0, digits = 0;
    while (i < t.size && (t.at[i] == ' ' || t.at[i] == '+')) i++;
    bool minus = i < t.size && t.at[i] == '-';
    if (minus) i++;
    for (bool point = false; i < t.size && digits < 30; i++) {
        char c = t.at[i];
        if ((c == '.' || c == ',') && !point) { point = true; continue; }
        if (c < '0' || c > '9') break;
        digits++;
        if (point) v += (c - '0') * (unit /= 10);
        else v = v * 10 + (c - '0');
    }
    if (digits && i + 2 < t.size && (t.at[i] | 32) == 'e' && t.at[i + 1] == '-') { // very small peaks are written with an exponent
        u32 e = 0;
        for (i += 2; i < t.size && t.at[i] >= '0' && t.at[i] <= '9' && e < 100; i++) e = e * 10 + (u32)(t.at[i] - '0');
        v *= pow(10, -(double)e);
    }
    *found = digits > 0;
    return minus ? -v : v;
}

static float float_for(const so_in *in, u32 what, double least, double most) {
    so_str t;
    bool found = false;
    double v = best(in, what, &t, 1) ? number_of(t, &found) : 0;
    return found && v >= least && v <= most ? (float)v : NAN;
}

static u32 whole(so_str *t) { // takes the number from the start of a text; 0 when it is missing or too large
    u32 v = 0, i = 0;
    while (i < t->size && t->at[i] == ' ') i++;
    for (; i < t->size && t->at[i] >= '0' && t->at[i] <= '9'; i++) v = v < 100000 ? v * 10 + (u32)(t->at[i] - '0') : v;
    t->at += i;
    t->size -= i;
    return v < 100000 ? v : 0;
}

static u32 pair_for(const so_in *in, u32 what, u32 *of) { // "3", "03/12", "3 of 12"
    so_str t;
    if (!best(in, what, &t, 1)) return 0;
    u32 v = whole(&t);
    while (t.size && *t.at == ' ') { t.at++; t.size--; }
    u32 skip = t.size && *t.at == '/' ? 1 : t.size > 2 && !memcmp(t.at, "of", 2) ? 2 : 0;
    if (skip && of) { t.at += skip; t.size -= skip; *of = whole(&t); }
    return v;
}

// Track numbers with a disc in them. "B2" is track 2 of the second side of a vinyl record, "B" a side with a single
// track; "2-01" and "2.01" are disc 2, track 1. A side counts as a disc.
static void number_of_record(const so_in *in, so_tags *t) {
    so_str s;
    if (!best(in, SO_TRACK, &s, 1) || !s.size) return;
    u32 side = (u32)(s.at[0] | 32) - 'a' + 1, disc = side <= 26 ? 0 : whole(&s), digits;
    if (side > 26 && (!disc || disc > 99 || s.size < 3 || (*s.at != '-' && *s.at != '.'))) return;
    s.at++; s.size--;
    digits = s.size;
    u32 track = whole(&s);
    if (s.size || (side <= 26 ? digits && !track : digits < 2 || !track)) return;
    if (side <= 26) { t->disc = SO_MAX(t->disc, side); t->track = digits ? track : 1; }
    else if (!t->disc || t->disc == disc) { t->disc = disc; t->track = track; }
}

static u32 year_for(const so_in *in, u32 what) { // the first group of exactly 4 digits, or the start of one with at least 8 (20210504)
    so_str t[4];
    u32 n = best(in, what, t, 4);
    for (u32 k = 0; k < n; k++) for (u32 i = 0, run; i < t[k].size; i += run + 1) {
        const char *p = t[k].at + i;
        for (run = 0; i + run < t[k].size && p[run] >= '0' && p[run] <= '9'; run++) {}
        if (run != 4 && run < 8) continue;
        u32 y = (u32)(p[0] - '0') * 1000 + (u32)(p[1] - '0') * 100 + (u32)(p[2] - '0') * 10 + (u32)(p[3] - '0');
        if (y >= 1000 && y < 3000) return y;
    }
    return 0;
}

static bool looks_timed(so_str t) { // whether there is a "[0:" or "[00:" near the start
    for (u32 i = 0; i + 4 < t.size && i < 500; i++) {
        if (t.at[i] == '[' && t.at[i + 1] >= '0' && t.at[i + 1] <= '9' && (t.at[i + 2] == ':' || t.at[i + 3] == ':')) return true;
    }
    return false;
}

static void make_answer(so_in *in) {
    so_tags *t = in->out;
    answer a = { .in = in };
    struct { u32 at, size; } field[SO_FIELDS];
    so_str v[64];
    for (u32 f = 0; f < SO_FIELDS; f++) {
        u32 n = best(in, f, v, SO_LEN(v)), k = 0;
        if (!n && (f == SO_ARTIST || f == SO_ARTISTS)) n = best(in, f == SO_ARTIST ? SO_ARTISTS : SO_ARTIST, v, SO_LEN(v));
        a.start = a.size;
        a.count = 0;
        switch (f) {
            case SO_GENRE: // a single text may hold several genres; of several texts, each is one genre
                if (n == 1) add_genres(&a, v[0]);
                else for (; k < n; k++) add_genre(&a, v[k]);
                break;
            case SO_ARTISTS:
                if (n == 1) add_artists(&a, v[0]);
                else for (; k < n; k++) add(&a, v[k], "\x1f");
                break;
            case SO_MB_ARTIST: case SO_MB_ALBUM_ARTIST:
                for (; k < n; k++) for (u32 i = 0, from = 0; i <= v[k].size; i++) if (i == v[k].size || v[k].at[i] == '/' || v[k].at[i] == ';') {
                    add(&a, (so_str){ v[k].at + from, i - from }, "\x1f");
                    from = i + 1;
                }
                break;
            case SO_LYRICS: while (k < n && !looks_timed(v[k])) k++; // fall through
            case SO_TITLE: case SO_ALBUM: case SO_SORT_TITLE: case SO_SORT_ALBUM: case SO_MB_TRACK: case SO_MB_ALBUM: case SO_COMMENT:
                for (u32 i = 0; i <= n && !a.count; i++) if (i || k < n) add(&a, v[i ? i - 1 : k], f == SO_LYRICS ? NULL : "");
                break;
            default: for (; k < n; k++) add(&a, v[k], ", ");
        }
        if (f == SO_ARTISTS && a.count == 1) a.size = a.start; // the same as SO_ARTIST
        field[f].at = a.start;
        field[f].size = a.size - a.start;
        if (so_reserve(&a.text, &a.room, (u64)a.size + 1)) a.text[a.size++] = 0;
        else in->problem = SOTTO_NO_MEMORY;
    }
    if (in->problem) { so_free(a.text); return; }
    char *exact = so_resize(a.text, a.size, 1);
    t->memory = exact ? exact : a.text;
    for (u32 f = 0; f < SO_FIELDS; f++) t->field[f] = (so_str){ (char *)t->memory + field[f].at, field[f].size };

    t->year = year_for(in, SO_FIRST_DATE);
    if (!t->year) t->year = year_for(in, SO_DATE);
    t->track = pair_for(in, SO_TRACK, &t->tracks);
    t->disc = pair_for(in, SO_DISC, &t->discs);
    number_of_record(in, t);
    if (!t->tracks) t->tracks = pair_for(in, SO_TRACKS, NULL);
    if (!t->discs) t->discs = pair_for(in, SO_DISCS, NULL);
    so_str c;
    t->compilation = best(in, SO_COMPILATION, &c, 1) && (*c.at == '1' || (*c.at | 32) == 't' || (*c.at | 32) == 'y');
    t->track_gain = float_for(in, SO_TRACK_GAIN, -80, 80);
    t->track_peak = float_for(in, SO_TRACK_PEAK, 0, 100);
    t->album_gain = float_for(in, SO_ALBUM_GAIN, -80, 80);
    t->album_peak = float_for(in, SO_ALBUM_PEAK, 0, 100);
    // R128 gains are in 1/256 dB and aim at -23 LUFS, 5 dB below ReplayGain.
    float r = float_for(in, SO_TRACK_R128, -32768, 32767);
    if (!isnan(r)) t->track_gain = r / 256 + 5;
    r = float_for(in, SO_ALBUM_R128, -32768, 32767);
    if (!isnan(r)) t->album_gain = r / 256 + 5;
}

static void make_length(so_in *in) {
    so_tags *t = in->out;
    u32 clock = in->clock ? in->clock : t->format.rate;
    if (clock && in->samples && in->samples < 1ull << 50) {
        t->length_ms = SO_MAX((in->samples * 1000 + clock / 2) / clock, 1u);
        t->samples = clock == t->format.rate ? in->samples : so_scale(in->samples, t->format.rate, clock);
    } else t->length_exact = false;
    u64 sound = in->sound ? in->sound : in->file->size - SO_MIN(in->file->size, t->picture_size), held = in->held ? in->held : in->samples;
    u64 counted = so_scale(sound, clock * 8ull, held), told = in->told;
    if (t->format.codec == SOTTO_CODEC_PCM) told = (u64)t->format.rate * t->format.bits * t->format.channels;
    if (counted > told / 8 * 7 && counted < told / 8 * 9) counted = told;
    if (t->length_ms) t->format.kbps = in->kbps ? in->kbps : (u32)SO_MIN((counted + 500) / 1000, (u64)1000000);
}

static bool read_format(so_in *in) {
    u64 at = 0;
    for (u64 next; (next = so_id3v2(in, at)) != at;) at = next;
    u8 h[16] = { 0 };
    const u8 *p;
    size_t n = so_some(in, at, sizeof h, &p);
    memcpy(h, p, n);
    static const struct { char start[5]; u8 at; bool (*read)(so_in *in, u64 at); } formats[] = {
        { "fLaC", 0, so_flac }, { "OggS", 0, so_ogg }, { "ftyp", 4, so_mp4 }, { "RIFF", 0, so_riff }, { "FORM", 0, so_riff }, { "wvpk", 0, so_wavpack },
        { "\x1a\x45\xdf\xa3", 0, so_matroska }, { "\x30\x26\xb2\x75", 0, so_asf }, { "MAC ", 0, so_other }, { "MPCK", 0, so_other },
        { "MP+\x07", 0, so_other }, { "MP+\x17", 0, so_other }, { "TTA1", 0, so_other }, { "tBaK", 0, so_other }, { "RF64", 0, so_riff },
        { "BW64", 0, so_riff }, { "riff", 0, so_riff }, { "caff", 0, so_riff }, { "DSD ", 0, so_riff }, { "FRM8", 0, so_riff }, { ".snd", 0, so_riff },
        { "moov", 4, so_mp4 }, { "mdat", 4, so_mp4 }, { "free", 4, so_mp4 }, { "skip", 4, so_mp4 }, { "wide", 4, so_mp4 }
    };
    for (u32 k = 0; k < SO_LEN(formats); k++) if (so_is(h + formats[k].at, formats[k].start)) {
        for (u32 i = 0; i < in->values; i++) in->value[i].rank |= 128; // an ID3 tag in front ranks below the format's own tags
        return formats[k].read(in, at);
    }
    return so_mpeg(in, at, true);
}

i32 so_tags_read(const so_reader *file, so_tags *out) {
    *out = (so_tags){ .track_gain = NAN, .track_peak = NAN, .album_gain = NAN, .album_peak = NAN };
    for (u32 i = 0; i < SO_FIELDS; i++) out->field[i] = SO_STR("");
    so_reader sane = *file;
    sane.size = SO_MIN(sane.size, 1ull << 60);
    so_in in = { .file = &sane, .out = out, .reads_left = 4000, .bytes_left = 32 << 20 };
    bool known = read_format(&in) && out->format.rate && out->format.rate < 100000000 && out->format.channels && out->format.channels < 256;
    if (known && !in.problem) {
        convert_old_text(&in);
        make_answer(&in);
        make_length(&in);
    }
    so_free(in.window.p);
    so_free(in.other.p);
    so_free(in.copy);
    so_free(in.value);
    so_free(in.text);
    return in.problem ? in.problem : known ? SOTTO_OK : SOTTO_BAD_FILE;
}

void so_tags_free(so_tags *t) {
    so_free(t->memory);
    *t = (so_tags){ 0 };
}

// ---- The picture ----
i32 so_tags_picture(const so_reader *file, const so_tags *t, size_t most, u8 **out, size_t *size) {
    *out = NULL;
    *size = 0;
    if (!t->picture_size) return SOTTO_NOT_FOUND;
    bool text = t->picture_steps & SO_PICTURE_BASE64;
    u64 room = text ? t->picture_size / 4 * 3 : t->picture_size;
    if (room > (u64)most + (t->picture_steps & SO_PICTURE_BLOCK ? 4096 : 0) || t->picture_size > SIZE_MAX / 2
        || t->picture_size > file->size) return SOTTO_BAD_FILE;
    size_t need = (size_t)t->picture_size, have = 0;
    u8 *p = so_resize(NULL, need, 1);
    if (!p) return SOTTO_NO_MEMORY;
    i32 result = SOTTO_OK;
    if (t->picture_flow == SO_PLAIN) while (have < need) {
        i64 n = file->read(file->user, t->picture_at + have, p + have, need - have);
        if (n <= 0) { result = n < 0 && n >= INT32_MIN ? (i32)n : SOTTO_BAD_FILE; break; }
        have += SO_MIN((u64)n, need - have);
    } else {
        so_in in = { .file = file, .reads_left = UINT32_MAX, .bytes_left = UINT64_MAX };
        so_flow f = { .in = &in, .at = t->picture_at, .page = t->picture_page, .kind = t->picture_flow, .left = file->size - SO_MIN(file->size,
            t->picture_at) };
        const u8 *part;
        if (f.kind == SO_PAGES && !so_page_at(&f)) result = in.problem ? in.problem : SOTTO_BAD_FILE;
        bool shorter = f.kind == SO_UNSYNC; // removing the inserted zeros makes the picture shorter than its size in the file
        if (shorter) f.left = SO_MIN(f.left, t->picture_size);
        for (size_t n; have < need && result == SOTTO_OK; have += n) {
            n = SO_MIN(need - have, (size_t)MOST_STEP);
            size_t got = so_flow_some(&f, n, &part);
            if (in.problem || (got < n && !shorter)) result = in.problem ? in.problem : SOTTO_BAD_FILE;
            else if (got < n) need = have + got;
            if (result == SOTTO_OK) memcpy(p + have, part, SO_MIN(n, got));
        }
        if (result == SOTTO_OK && have > need) have = need;
        so_free(in.window.p);
        so_free(in.other.p);
        so_free(in.copy);
    }
    if (text) need = so_from_base64(p, need);
    if (t->picture_steps & SO_PICTURE_BLOCK && result == SOTTO_OK) { // header: type, MIME type, description, width, height, depth, colours, size
        u64 at = 4;
        for (int i = 0; i < 2 && at + 4 <= need; i++) at += 4 + (u64)so_b32(p + at);
        at += 16;
        if (at + 4 > need) result = SOTTO_BAD_FILE;
        else {
            size_t left = need - (size_t)at - 4;
            need = SO_MIN(left, (size_t)so_b32(p + at));
            memmove(p, p + at + 4, need);
        }
    }
    if (result == SOTTO_OK && (!need || need > most)) result = SOTTO_BAD_FILE;
    if (result != SOTTO_OK) { so_free(p); return result; }
    *out = p;
    *size = need;
    return SOTTO_OK;
}

bool so_tags_is_music(so_str path) {
    static const char ends[][6] = { "mp3", "flac", "m4a", "ogg", "opus", "wav", "aac", "m4b", "mp4", "oga", "aif", "aiff", "aifc", "wma", "wv", "ape", "mpc",
        "alac", "caf", "dsf", "dff",
        "mka", "webm", "tta", "tak", "w64", "rf64", "bwf", "wave", "mp2", "mp1", "ac3", "eac3", "ec3", "dts", "au", "snd", "spx", "mpp", "mp+", "m4r" };
    u32 dot = path.size, name;
    while (dot && path.at[dot - 1] != '.' && path.size - dot < 6) dot--;
    if (!dot || path.at[dot - 1] != '.') return false;
    for (name = dot - 1; name && path.at[name - 1] != '/' && path.at[name - 1] != '\\'; name--) {}
    if (dot - 1 == name || (path.at[name] == '.' && path.at[name + 1] == '_')) return false; // "._name", the metadata file macOS puts beside each file
    for (u32 i = 0; i < SO_LEN(ends); i++) if (same_letters(path.at + dot, path.size - dot, ends[i])) return true;
    return false;
}
