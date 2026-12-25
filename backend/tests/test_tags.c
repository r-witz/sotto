// Tests the tag reader. The files are built here byte by byte, so the correct answer is known. Each file is read whole,
// in short pieces, with a disk that fails at every read, and with every allocation failing. The answer must be the
// same, or an error.
#include "../src/tags.h"
#include "test.h"
#include <math.h>
#include <stdarg.h>
#include <string.h>
#if !defined(_WIN32)
#include <dirent.h>
#endif

// ---- Building files ----
typedef struct buf { u8 p[1 << 21]; size_t n; struct { size_t at; int kind; } open[16]; int depth; } buf;

static void bytes(buf *b, const void *p, size_t n) { CHECK(b->n + n <= sizeof b->p); memcpy(b->p + b->n, p, n); b->n += n; }
static void number(buf *b, u64 v, int size, bool big) { for (int i = 0; i < size; i++) b->p[b->n++] = (u8)(v >> 8 * (big ? size - 1 - i : i)); }

// B1..B8, L1..L8: numbers, big-endian or little-endian (B8 and L8 take a u64, the others an int). S: text. Z: text and
// a zero byte. N: this many zero bytes. D: bytes and their count.
static void add(buf *b, const char *what, ...) {
    va_list v;
    va_start(v, what);
    for (const char *w = what; *w; w++) {
        if (*w == ' ') continue;
        if (*w == 'S' || *w == 'Z') { const char *s = va_arg(v, const char *); bytes(b, s, strlen(s) + (*w == 'Z')); }
        else if (*w == 'N') { int n = va_arg(v, int); while (n--) b->p[b->n++] = 0; }
        else if (*w == 'D') { const void *p = va_arg(v, const void *); bytes(b, p, (size_t)va_arg(v, int)); }
        else { int size = w[1] - '0'; number(b, size == 8 ? va_arg(v, u64) : (u64)(u32)va_arg(v, int), size, *w == 'B'); w++; }
    }
    va_end(v);
}
#define TEXT(s) s, (int)sizeof(s) - 1

// Sizes that are only known at the end.
typedef enum kind { MP4_SIZE, BIG, LITTLE, SYNCSAFE, BIG3, BIG64, ASF_SIZE, EBML } kind;
static size_t begin(buf *b, kind k) { size_t at = b->n; number(b, 0, k == BIG3 ? 3 : k == BIG64 || k == ASF_SIZE || k == EBML ? 8 : 4, true); return at; }
static void end_(buf *b, size_t at, kind k) { // an MP4 size includes itself and stands before the name; an ASF size also includes the 16 bytes of the name
    size_t now = b->n, n = now - at - (k == MP4_SIZE ? 0 : k == BIG3 ? 3 : k == BIG64 || k == EBML ? 8 : 4) + (k == ASF_SIZE ? 20 : 0);
    b->n = at;
    if (k == SYNCSAFE) number(b, (n & 127) | (n >> 7 & 127) << 8 | (n >> 14 & 127) << 16 | (n >> 21) << 24, 4, true);
    else number(b, k == EBML ? n | 1ull << 56 : n, k == BIG3 ? 3 : k == BIG64 || k == ASF_SIZE || k == EBML ? 8 : 4, k != LITTLE && k != ASF_SIZE);
    b->n = now;
}

// ---- Reading ----
typedef struct disk { const buf *b; u64 reads, bytes, fail, seed; bool pieces; } disk;
static i64 read_disk(void *user, u64 at, void *to, size_t size) {
    disk *d = user;
    if (++d->reads == d->fail) return -5;
    if (at >= d->b->n) return 0;
    size = SO_MIN(size, (size_t)(d->b->n - at));
    if (d->pieces) { d->seed = d->seed * 6364136223846793005u + 1; size = SO_MIN(size, (size_t)(d->seed >> 33) % 700 + 1); }
    memcpy(to, d->b->p + at, size);
    d->bytes += size;
    return (i64)size;
}

static bool same_float(float a, float b) { return (isnan(a) && isnan(b)) || a == b; }
static bool same(const so_tags *a, const so_tags *b) {
    if (memcmp(&a->format, &b->format, sizeof a->format) || a->samples != b->samples || a->length_ms != b->length_ms
        || a->length_exact != b->length_exact) return false;
    for (int i = 0; i < SO_FIELDS; i++) if (a->field[i].size != b->field[i].size || memcmp(a->field[i].at, b->field[i].at, a->field[i].size)) return false;
    return a->year == b->year && a->track == b->track && a->tracks == b->tracks && a->disc == b->disc && a->discs == b->discs
        && a->picture_at == b->picture_at && a->picture_size == b->picture_size
        && same_float(a->track_gain, b->track_gain) && same_float(a->album_gain, b->album_gain) && same_float(a->track_peak, b->track_peak)
            && same_float(a->album_peak, b->album_peak);
}

static so_tags t; // the tags of the last file
static disk last;
static void load(const buf *b, const char *name) {
    so_tags other;
    if (getenv("SO_SEEDS")) { // writes the files as seeds for the fuzzer
        static int count;
        char path[4096];
        snprintf(path, sizeof path, "%s/test_%03d", getenv("SO_SEEDS"), count++);
        FILE *f = fopen(path, "wb");
        CHECK(f && fwrite(b->p, 1, b->n, f) == b->n && !fclose(f), "%s", path);
    }
    so_tags_free(&t);
    last = (disk){ .b = b };
    so_reader r = { &last, read_disk, b->n };
    i32 result = so_tags_read(&r, &t);
    CHECK(result == SOTTO_OK, "%s: %d", name, result);
    disk d = { .b = b, .pieces = true, .seed = b->n };
    r.user = &d;
    CHECK(so_tags_read(&r, &other) == result && same(&t, &other), "%s in pieces", name);
    so_tags_free(&other);
    for (u64 k = 1; k <= last.reads; k++) {
        d = (disk){ .b = b, .fail = k };
        CHECK(so_tags_read(&r, &other) == -5, "%s, read %d fails", name, (int)k);
        so_tags_free(&other);
    }
    for (u64 k = 1;; k++) {
        d = (disk){ .b = b };
        so_fail_alloc(k);
        i32 got = so_tags_read(&r, &other);
        so_fail_alloc(0);
        bool fine = got == SOTTO_OK && same(&t, &other);
        CHECK(got == SOTTO_NO_MEMORY || fine, "%s, allocation %d fails: %d", name, (int)k, got);
        so_tags_free(&other);
        if (fine || k > 100) break;
    }
    for (size_t n = 0; n < b->n; n += n < 600 ? 1 : n / 7) { // cut short: any answer is fine, but no crash
        buf *cut = malloc(sizeof *cut);
        memcpy(cut->p, b->p, n);
        cut->n = n;
        d = (disk){ .b = cut };
        r.size = n;
        so_tags_read(&r, &other);
        so_tags_free(&other);
        free(cut);
    }
}

static void refuse(const buf *b, const char *name, i32 want) {
    so_tags_free(&t);
    last = (disk){ .b = b };
    i32 result = so_tags_read(&(so_reader){ &last, read_disk, b->n }, &t);
    CHECK(result == want, "%s: %d", name, result);
}

static void check_picture(const buf *b, const char *name, const void *want, size_t size) {
    disk d = { .b = b, .pieces = true, .seed = 3 };
    so_reader r = { &d, read_disk, b->n };
    u8 *p;
    size_t n;
    i32 result = so_tags_picture(&r, &t, 1 << 20, &p, &n);
    CHECK(result == SOTTO_OK && n == size && !memcmp(p, want, n), "%s: picture %d, %d bytes", name, result, (int)n);
    so_free(p);
    CHECK(size < 2 || so_tags_picture(&r, &t, size - 1, &p, &n) == SOTTO_BAD_FILE, "%s: picture larger than wanted", name);
    for (u64 k = 1; k < 4; k++) {
        so_fail_alloc(k);
        result = so_tags_picture(&r, &t, 1 << 20, &p, &n);
        so_fail_alloc(0);
        CHECK(result == SOTTO_OK || (result == SOTTO_NO_MEMORY && !p), "%s", name);
        so_free(p);
    }
}

#define IS(what, want) CHECK(!strcmp(t.field[what].at, want), "%s: \"%s\", not \"%s\"", name, t.field[what].at, want)
#define NUMBER(what, want) CHECK(t.what == (want), "%s: %s is %lld, not %lld", name, #what, (long long)t.what, (long long)(want))
#define NEAR(what, want) CHECK(fabsf(t.what - (float)(want)) < 1e-4f, "%s: %s is %f", name, #what, (double)t.what)
static void format(const char *name, u32 codec, u32 rate, u32 bits, u32 channels, bool lossless, u64 samples, bool exact) {
    CHECK(t.format.codec == codec && t.format.rate == rate && t.format.bits == bits && t.format.channels == channels && t.format.lossless == lossless,
          "%s: codec %u rate %u bits %u channels %u lossless %d", name, t.format.codec, t.format.rate, t.format.bits, t.format.channels, t.format.lossless);
    CHECK(t.samples == samples && t.length_exact == exact, "%s: %llu samples, exact %d", name, (unsigned long long)t.samples, t.length_exact);
    CHECK(!samples || t.length_ms == SO_MAX((samples * 1000 + rate / 2) / rate, 1u), "%s: %llu ms", name, (unsigned long long)t.length_ms);
}

static buf *fresh(void) { static buf b; b.n = 0; b.depth = 0; return &b; }
static const u8 cover[] = "\xff\xd8\xff\xe0" "a picture, or so", small[] = "\x89PNG small";

// ---- MP3 and ID3 ----
// 128 kbit/s, 44100 Hz, stereo: 417 bytes each. table: a LAME header says that 100 + 200 samples are padding.
static void mp3_frames(buf *b, int count, bool table) {
    for (int i = 0; i < count; i++) {
        size_t at = b->n;
        add(b, "B4 N", (int)0xfffb9000, 413);
        if (i || !table) continue;
        size_t now = b->n;
        b->n = at + 36;
        add(b, "S B4 B4 B4", "Info", 3, count - 1, count * 417);
        add(b, "S N", "LAME3.100", 12);
        add(b, "B3", 100 << 12 | 200);
        b->n = now;
    }
}

static size_t id3(buf *b, int version, int flags) { add(b, "S B1 B1 B1", "ID3", version, 0, flags); return begin(b, SYNCSAFE); }
static void frame(buf *b, int version, const char *name, const void *p, int size) {
    if (version == 2) add(b, "S B3 D", name, size, p, size);
    else if (version == 3) add(b, "S B4 B2 D", name, size, 0, p, size);
    else add(b, "S B4 B2 D", name, (size & 127) | (size >> 7 & 127) << 8 | (size >> 14) << 16, 0, p, size);
}

static void test_id3(void) {
    const char *name = "ID3v2.4";
    buf *b = fresh();
    size_t tag = id3(b, 4, 0);
    frame(b, 4, "TIT2", TEXT("\3Žluť 夜"));
    frame(b, 4, "TPE1", TEXT("\3Ann\0Bob"));
    frame(b, 4, "TALB", TEXT("\1\xff\xfe" "A\0l\0\x42\x04"));
    frame(b, 4, "TPE2", TEXT("\2\0V\0A"));
    frame(b, 4, "TCON", TEXT("\0" "17\0Soul"));
    frame(b, 4, "TRCK", TEXT("\0" "03/12"));
    frame(b, 4, "TPOS", TEXT("\0" "1/2"));
    frame(b, 4, "TDRC", TEXT("\0" "2021-05-04"));
    frame(b, 4, "TDOR", TEXT("\0" "1999"));
    frame(b, 4, "TCMP", TEXT("\0" "1"));
    frame(b, 4, "TXXX", TEXT("\0replaygain_track_gain\0-6.54 dB"));
    frame(b, 4, "TXXX", TEXT("\0REPLAYGAIN_TRACK_PEAK\0" "9,8e-01"));
    frame(b, 4, "TXXX", TEXT("\3MusicBrainz Artist Id\0one\0two"));
    frame(b, 4, "UFID", TEXT("http://musicbrainz.org\0the-recording"));
    frame(b, 4, "UFID", TEXT("http://www.example.org\0another"));
    frame(b, 4, "COMM", TEXT("\0engiTunNORM\0 00001234"));
    frame(b, 4, "COMM", TEXT("\0eng\0A comment"));
    frame(b, 4, "USLT", TEXT("\3deu\0Zeile eins\nZeile zwei"));
    frame(b, 4, "USLT", TEXT("\3eng\0Line one"));
    frame(b, 4, "SYLT", TEXT("\3eng\2\1\0First\0\0\0\3\xe8Second\0\0\1\x11\x70"));
    frame(b, 4, "RVA2", TEXT("album\0\1\xfe\x00\x10\x40\x00"));
    frame(b, 4, "APIC", "\0image/png\0\4back\0\x89PNG small", 27);
    u8 picture[14 + sizeof cover] = "\0image/jpeg\0\3";
    memcpy(picture + 14, cover, sizeof cover);
    frame(b, 4, "APIC", picture, sizeof picture);
    add(b, "N", 300);
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, true);
    load(b, name);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 39 * 1152 - 300, true);
    IS(SO_TITLE, "Žluť 夜"); IS(SO_ARTIST, "Ann, Bob"); IS(SO_ARTISTS, "Ann\x1f" "Bob"); IS(SO_ALBUM, "Alт"); IS(SO_ALBUM_ARTIST, "VA");
    IS(SO_GENRE, "Rock\x1fSoul");
    IS(SO_MB_TRACK, "the-recording"); IS(SO_MB_ARTIST, "one\x1ftwo"); IS(SO_COMMENT, "A comment"); IS(SO_LYRICS, "[00:01.000]First\n[01:10.000]Second");
    NUMBER(track, 3); NUMBER(tracks, 12); NUMBER(disc, 1); NUMBER(discs, 2); NUMBER(year, 1999); NUMBER(compilation, true);
    NEAR(track_gain, -6.54); NEAR(track_peak, 0.98); NEAR(album_gain, -1); NEAR(album_peak, 0.5);
    NUMBER(format.kbps, 128);
    CHECK(last.reads == 1, "%d reads", (int)last.reads);
    check_picture(b, name, cover, sizeof cover);

    name = "UTF-16 beside Shift-JIS";
    b = fresh();
    tag = id3(b, 3, 0);
    frame(b, 3, "TIT2", TEXT("\1\xff\xfe" "C\0a\0f\0\xe9\0"));
    frame(b, 3, "TPE1", TEXT("\0\x83T\x83N\x83\x89\x8d\xe7\x82\xad"));
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, false);
    load(b, name);
    IS(SO_TITLE, "Café"); IS(SO_ARTIST, "サクラ咲く");

    name = "MP3 with everything in front, and a large APE tag behind";
    b = fresh();
    tag = id3(b, 4, 0);
    frame(b, 4, "TIT2", TEXT("\0T"));
    frame(b, 4, "TPE1", TEXT("\0A"));
    frame(b, 4, "TALB", TEXT("\0B"));
    frame(b, 4, "TXXX", TEXT("\0replaygain_track_gain\0-6.54 dB"));
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, true);
    add(b, "S L4 L4 L4 L4 N L4 L4 Z N", "APETAGEX", 2000, 9000 + 14 + 32, 1, 0, 0, 9000, 0, "Other", 9000);
    add(b, "S L4 L4 L4 L4 N", "APETAGEX", 2000, 9000 + 14 + 32, 1, 0, 8);
    load(b, name);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 39 * 1152 - 300, true);

    name = "ID3v2.3, all bytes unsynchronised, extended header";
    b = fresh();
    tag = id3(b, 3, 0xc0);
    add(b, "B4 B2 B4", 6, 0, 0);
    frame(b, 3, "TIT2", TEXT("\1\xff\xfe" "O\0k\0")); // 0xff 0xfe must be stored as 0xff 0x00 0xfe; this is done below
    frame(b, 3, "TYER", TEXT("\0" "1987"));
    frame(b, 3, "TPE1", TEXT("\0Last"));
    for (size_t i = tag + 4; i < b->n; i++) if (b->p[i] == 0xff) { memmove(b->p + i + 2, b->p + i + 1, b->n - i - 1); b->p[i + 1] = 0; b->n++; }
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, false);
    load(b, name);
    IS(SO_TITLE, "Ok"); IS(SO_ARTIST, "Last"); NUMBER(year, 1987);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 40 * 1152, true);

    name = "ID3v2.4, one frame unsynchronised, with its length in front; another compressed";
    b = fresh();
    tag = id3(b, 4, 0);
    add(b, "S B4 B2 B4 D", "TIT2", 4 + 6, 0x0003, 5, TEXT("\0A\xff\0\xe0" "B"));
    add(b, "S B4 B2 B4 D", "TPE1", 4 + 4, 0x0009, 5, TEXT("junk"));
    frame(b, 4, "TALB", TEXT("\0Behind"));
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, false);
    load(b, name);
    IS(SO_TITLE, "Aÿà" "B"); IS(SO_ARTIST, ""); IS(SO_ALBUM, "Behind");

    name = "ID3v2.2";
    b = fresh();
    tag = id3(b, 2, 0);
    frame(b, 2, "TT2", TEXT("\0Old"));
    frame(b, 2, "TP1", TEXT("\1\xfe\xff\0N\0e\0w"));
    frame(b, 2, "TRK", TEXT("\0" "7"));
    frame(b, 2, "TCO", TEXT("\0(4)Eurodisco"));
    frame(b, 2, "PIC", "\0PNG\3\0\x89PNG small", 6 + (int)sizeof small);
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, false);
    load(b, name);
    IS(SO_TITLE, "Old"); IS(SO_ARTIST, "New"); IS(SO_GENRE, "Disco\x1f" "Eurodisco"); NUMBER(track, 7);
    check_picture(b, name, small, sizeof small);

    name = "ID3v2.4 with the plain sizes of iTunes";
    b = fresh();
    tag = id3(b, 4, 0);
    add(b, "S B4 B2 B1 N", "TIT2", 201, 0, 3, 200);
    memset(b->p + b->n - 200, 'x', 200);
    add(b, "S B4 B2 B1 S", "TALB", 6, 0, 3, "Album");
    end_(b, tag, SYNCSAFE);
    mp3_frames(b, 40, false);
    load(b, name);
    CHECK(t.field[SO_TITLE].size == 200);
    IS(SO_ALBUM, "Album");

    name = "two tags, junk, ID3v1";
    b = fresh();
    tag = id3(b, 3, 0);
    frame(b, 3, "TIT2", TEXT("\0First"));
    end_(b, tag, SYNCSAFE);
    tag = id3(b, 3, 0);
    frame(b, 3, "TIT2", TEXT("\0Second"));
    frame(b, 3, "TPE1", TEXT("\0Artist"));
    end_(b, tag, SYNCSAFE);
    add(b, "N S N", 3000, "junk \xff\xfb\x90 junk", 700);
    mp3_frames(b, 40, true);
    size_t v1 = b->n;
    add(b, "S S N", "TAG", "Title of old", 113);
    b->n = v1 + 63;
    add(b, "S", "Alb");
    b->n = v1 + 93;
    add(b, "S S N B1 B1", "1987", "Note", 25, 9, 17);
    load(b, name);
    IS(SO_TITLE, "First"); IS(SO_ARTIST, "Artist"); IS(SO_ALBUM, "Alb"); IS(SO_COMMENT, "Note"); IS(SO_GENRE, "Rock"); NUMBER(track, 9); NUMBER(year, 1987);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 39 * 1152 - 300, true);
}

static void ape_item(buf *b, const char *name, const void *p, int size, int flags) { add(b, "L4 L4 Z D", size, flags, name, p, size); }
static void ape_tag(buf *b) {
    size_t at = b->n;
    add(b, "S L4 L4 L4 L4 N", "APETAGEX", 2000, 0, 6, (int)0xa0000000, 8);
    size_t from = b->n;
    ape_item(b, "Title", TEXT("Ape"), 0);
    ape_item(b, "Artist", TEXT("One\0Two"), 0);
    ape_item(b, "Track", TEXT("4/9"), 0);
    ape_item(b, "Year", TEXT("2003-01-01"), 0);
    ape_item(b, "REPLAYGAIN_ALBUM_GAIN", TEXT("+3.25 dB"), 0);
    ape_item(b, "Cover Art (Front)", "cover.jpg\0\xff\xd8\xff\xe0" "a picture, or so", 10 + (int)sizeof cover, 2);
    int size = (int)(b->n - from) + 32;
    add(b, "S L4 L4 L4 L4 N", "APETAGEX", 2000, size, 6, (int)0x80000000, 8);
    size_t now = b->n;
    b->n = at + 12;
    add(b, "L4", size);
    b->n = now;
}

static void check_ape(const buf *b, const char *name) {
    IS(SO_TITLE, "Ape"); IS(SO_ARTIST, "One, Two"); NUMBER(track, 4); NUMBER(tracks, 9); NUMBER(year, 2003); NEAR(album_gain, 3.25);
    check_picture(b, name, cover, sizeof cover);
}

static void test_frames(void) {
    const char *name = "MP3 with an APE tag";
    buf *b = fresh();
    mp3_frames(b, 100, true);
    ape_tag(b);
    load(b, name);
    check_ape(b, name);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 99 * 1152 - 300, true);

    name = "MP3 without a table, large";
    b = fresh();
    mp3_frames(b, 1000, false);
    load(b, name);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 998 * 1152, false); // counted in frames of 417.96 bytes, the average size at 128 kbit/s
    CHECK(last.bytes < 80000, "%d bytes", (int)last.bytes);
    NUMBER(format.kbps, 128);

    name = "MP3 of 320 kbit/s whose first frame, with the table, has 128";
    b = fresh();
    mp3_frames(b, 1, true);
    b->n = 36;
    add(b, "S B4 B4 B4", "Info", 3, 9, 417 + 9 * 1044);
    b->n = 417;
    for (int i = 0; i < 9; i++) add(b, "B4 N", (int)0xfffbe000, 1044 - 4);
    load(b, name);
    format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, 9 * 1152 - 300, true);
    NUMBER(format.kbps, 320);

    for (int table = 0; table < 2; table++) {
        name = table ? "MP3 of a varying rate, with a table" : "MP3 of a varying rate";
        b = fresh();
        size_t at = b->n;
        if (table) {
            mp3_frames(b, 1, true);
            size_t now = b->n;
            b->n = at + 36;
            add(b, "S B4 B4 B4", "Xing", 3, 100, 417 + 50 * (417 + 208));
            b->n = now;
        }
        for (int i = 0; i < 100; i++) add(b, "B4 N", (int)(i & 1 ? 0xfffb5000 : 0xfffb9000), (i & 1 ? 208 : 417) - 4);
        ape_tag(b);
        load(b, name);
        NUMBER(format.kbps, 96); // (417 + 208) / 2 bytes in 1152 / 44100 s
    }

    // The data of iTunes counts as a length only when it fits the frames. The data of LAME has priority.
    static const char front[] = " 00000000 00000240 ", behind[] = " 0000000000008000 00000000 00000000";
    static const struct { const char *name; int version; bool table, lame, wide, txxx; int off; } said[] = {
        { "iTunSMPB, no table", 3, false, false, false, false, 0 }, { "iTunSMPB, UTF-16", 3, true, false, true, false, 0 },
        { "iTunSMPB, TXXX", 4, true, false, false, true, 0 }, { "iTunSMPB, version 2.2", 2, true, false, false, false, 0 },
        { "iTunSMPB beside LAME", 3, true, true, false, false, 0 }, { "iTunSMPB of another file", 3, true, false, false, false, 1 },
        { "iTunSMPB of another file, no table", 3, false, false, false, false, 6000 }
    };
    for (size_t k = 0; k < SO_LEN(said); k++) {
        char text[128], value[300];
        int n = 0, size;
        name = said[k].name;
        size = snprintf(text, sizeof text, "%s%s%08X%s", said[k].txxx ? "" : "eng", front, 39 * 1152 - 0x240 - 0x8000 + said[k].off, behind);
        CHECK(size > 0 && size < (int)sizeof text);
        const char *own = said[k].txxx ? text : text + 3, *title = "iTunSMPB";
        value[n++] = said[k].wide;
        if (!said[k].txxx) { memcpy(value + n, "eng", 3); n += 3; }
        for (int part = 0; part < 2; part++) {
            if (said[k].wide) { value[n++] = (char)0xff; value[n++] = (char)0xfe; }
            for (const char *c = part ? own : title; *c || !part; c++) {
                value[n++] = *c;
                if (said[k].wide) value[n++] = 0;
                if (!*c) break;
            }
        }
        b = fresh();
        size_t tag = id3(b, said[k].version, 0);
        frame(b, said[k].version, said[k].version == 2 ? "COM" : said[k].txxx ? "TXXX" : "COMM", value, n);
        end_(b, tag, SYNCSAFE);
        size_t at = b->n;
        mp3_frames(b, said[k].table ? 40 : 39, said[k].table);
        if (said[k].table && !said[k].lame) memset(b->p + at + 52, 0, 36);
        load(b, name);
        format(name, SOTTO_CODEC_MP3, 44100, 0, 2, false, said[k].lame ? 39 * 1152 - 300 : said[k].off ? 39 * 1152 : 0x8000, true);
        NUMBER(format.kbps, 128);
        IS(SO_COMMENT, "");
    }

    // The engine cannot play the free format. A single frame is not music, and neither are bytes of a program that look
    // like frames of layer 1.
    b = fresh();
    for (int i = 0; i < 20; i++) add(b, "B4 N", (int)0xfffb0000, 1000 - 4);
    refuse(b, "MP3, free format", SOTTO_NOT_SUPPORTED);
    b = fresh();
    mp3_frames(b, 1, false);
    refuse(b, "one frame", SOTTO_BAD_FILE);
    b = fresh();
    add(b, "S N", "\x7f" "ELF", 1000);
    for (int i = 0; i < 20; i++) add(b, "B4 N", (int)0xffff1000, 32 - 4);
    refuse(b, "a program", SOTTO_BAD_FILE);
    b = fresh();
    add(b, "S N", "\x7f" "ELF", 1000);
    mp3_frames(b, 4, false);
    add(b, "N", 1000);
    refuse(b, "a program with four frames", SOTTO_BAD_FILE);

    name = "ADTS";
    b = fresh();
    for (int i = 0; i < 50; i++) add(b, "B2 B1 B1 B1 B1 B1 N", 0xfff1, 0x50, 0x80 | 200 >> 11, 200 >> 3 & 255, (200 & 7) << 5 | 0x1f, 0xfc, 200 - 7);
    load(b, name);
    format(name, SOTTO_CODEC_AAC, 44100, 0, 2, false, 50 * 1024, true);
    NUMBER(format.kbps, 69); // 200 bytes in 1024 / 44100 s

    name = "ADTS, very short, with ID3v1";
    b = fresh();
    for (int i = 0; i < 4; i++) add(b, "B2 B1 B1 B1 B1 B1 N", 0xfff1, 0x50, 0x80, 11 >> 3, (11 & 7) << 5 | 0x1f, 0xfc, 11 - 7);
    add(b, "S N", "TAG", 125);
    load(b, name);
    format(name, SOTTO_CODEC_AAC, 44100, 0, 2, false, 4 * 1024, true);

    name = "AC-3";
    b = fresh();
    for (int i = 0; i < 20; i++) add(b, "B2 B2 B1 B1 B2 N", 0x0b77, 0, 0x14, 0x40, 0x4000, 768 - 8); // 192 kbit/s, 48000 Hz, stereo
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 48000, 0, 2, false, 20 * 1536, true);
    NUMBER(format.kbps, 192);
}

// ---- FLAC and Ogg ----
static void flac_info(buf *b, u64 samples) { // 44100 Hz, 16 bits, stereo
    add(b, "B2 B2 B3 B3 B8 N", 4096, 4096, 0, 0, (u64)44100 << 44 | 1ull << 41 | 15ull << 36 | samples, 16);
}
static void comments(buf *b, const char *const *list) {
    u32 n = 0;
    while (list[n]) n++;
    add(b, "L4 S L4", 4, "test", (int)n);
    for (u32 i = 0; i < n; i++) add(b, "L4 S", (int)strlen(list[i]), list[i]);
}
static void flac_with(buf *b, const char *const *list, bool picture) {
    add(b, "S B1 B3", "fLaC", 0, 34);
    flac_info(b, 100000);
    if (picture) {
        add(b, "B1 B3 B4 B4 S B4 S N B4 D", 6, 32 + 9 + 1 + (int)sizeof small, 4, 9, "image/png", 1, "x", 16, (int)sizeof small, small, (int)sizeof small);
        add(b, "B1 B3 B4 B4 S B4 N B4 D", 6, 32 + 10 + (int)sizeof cover, 3, 10, "image/jpeg", 0, 16, (int)sizeof cover, cover, (int)sizeof cover);
    }
    add(b, "B1", 0x84);
    size_t at = begin(b, BIG3);
    comments(b, list);
    end_(b, at, BIG3);
    add(b, "N", 500);
}

static void test_names(void) { // as FFmpeg and TagLib write them
    const char *name = "FLAC made of an MP3 by FFmpeg";
    buf *b = fresh();
    flac_with(b, (const char *const[]){ "lyrics-eng=La la", "TSO2=Beatles, The", "TDOR=1969-09-26", "date=2009", "TCMP=1", "sort_name=Way", NULL }, false);
    load(b, name);
    IS(SO_LYRICS, "La la"); IS(SO_SORT_ALBUM_ARTIST, "Beatles, The"); IS(SO_SORT_TITLE, "Way"); NUMBER(year, 1969); NUMBER(compilation, 1);
    name = "a cover in APE, its name in capitals";
    b = fresh();
    mp3_frames(b, 100, true);
    ape_item(b, "COVER ART (FRONT)", "c.jpg\0\xff\xd8\xff\xe0" "a picture, or so", 6 + (int)sizeof cover, 2);
    add(b, "S L4 L4 L4 L4 N", "APETAGEX", 2000, 8 + 18 + 6 + (int)sizeof cover + 32, 1, 0, 8);
    load(b, name);
    check_picture(b, name, cover, sizeof cover);
}

static void test_flac(void) {
    const char *name = "FLAC";
    buf *b = fresh();
    flac_with(b, (const char *const[]){ "title=T", "ARTIST=A", "Artist=B", "ALBUM ARTIST=C", "TRACKNUMBER=5", "TOTALTRACKS=11", "DISCNUMBER=2/3",
        "ORIGINALYEAR=1971", "DATE=2009", "LYRICS=a\r\nb", NULL }, true);
    load(b, name);
    format(name, SOTTO_CODEC_FLAC, 44100, 16, 2, true, 100000, true);
    IS(SO_TITLE, "T"); IS(SO_ARTIST, "A, B"); IS(SO_ALBUM_ARTIST, "C"); IS(SO_LYRICS, "a\nb");
    NUMBER(track, 5); NUMBER(tracks, 11); NUMBER(disc, 2); NUMBER(discs, 3); NUMBER(year, 1971);
    CHECK(isnan(t.track_gain) && isnan(t.album_peak));
    check_picture(b, name, cover, sizeof cover);
    CHECK(last.reads == 1);
}

static void page(buf *b, int flags, u64 time, int serial, int number_, const u8 *p, size_t size, bool goes_on) {
    add(b, "S B1 B1 L8 L4 L4 L4", "OggS", 0, flags, time, serial, number_, 0);
    size_t laces = size / 255 + !goes_on;
    add(b, "B1", (int)laces);
    for (size_t i = 0; i < laces; i++) add(b, "B1", (int)SO_MIN(size - i * 255, (size_t)255));
    bytes(b, p, size);
}

static void test_ogg(void) {
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const char *name = "Opus with a picture over several pages";
    static buf block, packet, head;
    static u8 large[70000];
    for (size_t i = 0; i < sizeof large; i++) large[i] = (u8)(i * 7 + i / 256);
    block.n = packet.n = head.n = 0;
    add(&block, "B4 B4 S B4 N B4 D", 3, 10, "image/jpeg", 0, 16, (int)sizeof large, large, (int)sizeof large);
    add(&packet, "S L4 S L4", "OpusTags", 4, "test", 5);
    add(&packet, "L4 S L4 S", 7, "TITLE=O", 21, "R128_TRACK_GAIN=-1024");
    add(&packet, "L4 S", (int)(23 + (block.n + 2) / 3 * 4), "METADATA_BLOCK_PICTURE=");
    for (size_t i = 0; i < block.n; i += 3) {
        u32 v = (u32)block.p[i] << 16 | (i + 1 < block.n ? (u32)block.p[i + 1] << 8 : 0) | (i + 2 < block.n ? block.p[i + 2] : 0);
        for (int k = 0; k < 4; k++) packet.p[packet.n++] = (u8)(i + (size_t)k > block.n ? '=' : digits[v >> (18 - 6 * k) & 63]);
    }
    add(&packet, "L4 S L4 S", 8, "ARTIST=X", 21, "R128_ALBUM_GAIN=+256 ");
    buf *b = fresh();
    add(&head, "S B1 B1 L2 L4 L2 B1", "OpusHead", 1, 2, 312, 44100, 0, 0);
    page(b, 2, 0, 77, 0, head.p, head.n, false);
    int pages = 1;
    for (size_t at = 0; at < packet.n; pages++) {
        size_t n = SO_MIN(packet.n - at, (size_t)255 * 255);
        page(b, at ? 1 : 0, at + n < packet.n ? UINT64_MAX : 0, 77, pages, packet.p + at, n, at + n < packet.n);
        at += n;
    }
    page(b, 0, 48000, 77, pages, large, 5000, false);
    page(b, 4, 96312, 77, pages + 1, large, 5000, false);
    load(b, name);
    format(name, SOTTO_CODEC_OPUS, 48000, 0, 2, false, 96000, true);
    NUMBER(format.kbps, 40); // 10000 bytes in 96312 samples, without the picture of 70000
    IS(SO_TITLE, "O"); IS(SO_ARTIST, "X"); NEAR(track_gain, 1); NEAR(album_gain, 6);
    check_picture(b, name, large, sizeof large);

    name = "Vorbis, two streams one behind the other";
    b = fresh();
    for (int link = 0; link < 2; link++) {
        head.n = packet.n = 0;
        add(&head, "B1 S L4 B1 L4 N B2", 1, "vorbis", 0, 2, 44100, 12, 0xb801);
        add(&packet, "B1 S", 3, "vorbis");
        comments(&packet, link ? (const char *const[]){ "TITLE=Second", NULL } : (const char *const[]){ "TITLE=First", NULL });
        add(&packet, "B1", 1);
        page(b, 2, 0, 5 + link, 0, head.p, head.n, false);
        page(b, 0, 0, 5 + link, 1, packet.p, packet.n, false);
        for (int i = 1; i < 40; i++) page(b, i == 39 ? 4 : 0, (u64)i * 1000, 5 + link, i + 1, large, 4000, false);
    }
    load(b, name);
    IS(SO_TITLE, "First");
    format(name, SOTTO_CODEC_VORBIS, 44100, 0, 2, false, 78000, true);

    name = "FLAC in Ogg";
    b = fresh();
    head.n = packet.n = 0;
    add(&head, "B1 S B2 B2 S B1 B3", 0x7f, "FLAC", 0x0100, 1, "fLaC", 0, 34);
    flac_info(&head, 5000);
    page(b, 2, 0, 9, 0, head.p, head.n, false);
    add(&packet, "B1 B3", 0x84, 100);
    comments(&packet, (const char *const[]){ "TITLE=F", NULL });
    page(b, 0, 0, 9, 1, packet.p, packet.n, false);
    page(b, 4, 5000, 9, 2, large, 3000, false);
    load(b, name);
    IS(SO_TITLE, "F");
    format(name, SOTTO_CODEC_FLAC, 44100, 16, 2, true, 5000, true);
}

// ---- MP4, Matroska, WMA ----
static void box(buf *b, const char *name) { b->open[b->depth].kind = MP4_SIZE; b->open[b->depth++].at = begin(b, MP4_SIZE); add(b, "S", name); }
static void shut(buf *b) { b->depth--; end_(b, b->open[b->depth].at, (kind)b->open[b->depth].kind); }
#define BOX(name, ...) do { box(b, name); __VA_ARGS__; shut(b); } while (0)
static void item(buf *b, const char *name, int type, const void *p, int size) { BOX(name, BOX("data", add(b, "B4 B4 D", type, 0, p, size))); }

static void movie(buf *b, bool lossless) {
    BOX("moov",
        BOX("mvhd", add(b, "N B4 B4 N", 12, 1000, 2000, 80));
        BOX("trak",
            BOX("tkhd", add(b, "B4 N B4 N", 7, 8, 1, 68));
            BOX("edts", BOX("elst", add(b, "B4 B4 B4 B4 B4", 0, 1, 2000, 1024, 0x10000)));
            BOX("mdia",
                BOX("mdhd", add(b, "N B4 B4 B4", 12, 44100, 1024 + 88200, 0));
                BOX("hdlr", add(b, "N S N", 8, "soun", 13));
                BOX("minf", BOX("stbl", BOX("stsd", add(b, "B4 B4", 0, 1);
                    BOX(lossless ? "alac" : "mp4a",
                        add(b, "N B2 N B2 B2 N B2 B2", 6, 1, 8, 2, 16, 4, 44100, 0);
                        if (lossless) BOX("alac", add(b, "B4 B4 B1 B1 B3 B1 N B4", 0, 4096, 0, 24, 0x280a0e, 2, 10, 48000));
                        else BOX("esds", add(b, "B4 B1 B1 B2 B1 B1 B1 B1 N B1 B1 B2 B3", 0, 3, 25, 1, 0, 4, 17, 0x40, 12, 5, 2, 0x1210, 0x060102))))))));
        BOX("udta", BOX("meta", add(b, "B4", 0);
            BOX("hdlr", add(b, "N S N", 8, "mdir", 13));
            BOX("ilst",
                item(b, "\xa9" "nam", 1, TEXT("Mp4"));
                item(b, "\xa9" "ART", 1, TEXT("Me"));
                item(b, "trkn", 0, TEXT("\0\0\0\3\0\14\0\0"));
                item(b, "gnre", 0, TEXT("\0\22"));
                item(b, "cpil", 21, TEXT("\1"));
                BOX("----", BOX("mean", add(b, "B4 S", 0, "com.apple.iTunes")); BOX("name", add(b, "B4 S", 0, "replaygain_track_gain"));
                    BOX("data", add(b, "B4 B4 S", 1, 0, "-1.50 dB")));
                BOX("----", BOX("mean", add(b, "B4 S", 0, "com.apple.iTunes")); BOX("name", add(b, "B4 S", 0, "iTunSMPB"));
                    BOX("data", add(b, "B4 B4 S", 1, 0, " 00000000 00000400 00000064 0000000000015824 00000000")));
                item(b, "covr", 13, cover, sizeof cover)))));
}

static void test_mp4(void) {
    const char *name = "MP4, the tags at the end";
    buf *b = fresh();
    BOX("ftyp", add(b, "S B4", "M4A ", 0));
    BOX("mdat", add(b, "N", 300000));
    movie(b, false);
    load(b, name);
    format(name, SOTTO_CODEC_AAC, 44100, 0, 2, false, 88100, true); // the length in the tag of Apple
    NUMBER(format.kbps, 1186); // 300000 bytes in 1024 + 88200 samples; the file claims 0
    IS(SO_TITLE, "Mp4"); IS(SO_ARTIST, "Me"); IS(SO_GENRE, "Rock"); NUMBER(track, 3); NUMBER(tracks, 12); NUMBER(compilation, true); NEAR(track_gain, -1.5);
    check_picture(b, name, cover, sizeof cover);
    CHECK(last.reads == 2 && last.bytes < 30000, "%d reads", (int)last.reads);

    name = "MP4 in fragments, whose edit list is that of the first part";
    b = fresh();
    BOX("ftyp", add(b, "S B4", "3gp6", 0));
    BOX("moov",
        BOX("mvhd", add(b, "N B4 B4 N", 12, 1000, 2000, 80));
        BOX("trak",
            BOX("tkhd", add(b, "B4 N B4 N", 7, 8, 1, 68));
            BOX("edts", BOX("elst", add(b, "B4 B4 B4 B4 B4", 0, 1, 2000, 0, 0x10000)));
            BOX("mdia",
                BOX("mdhd", add(b, "N B4 B4 B4", 12, 44100, 88200, 0));
                BOX("hdlr", add(b, "N S N", 8, "soun", 13));
                BOX("minf", BOX("stbl", BOX("stsd", add(b, "B4 B4", 0, 1);
                    BOX("mp4a", add(b, "N B2 N B2 B2 N B2 B2", 6, 1, 8, 2, 16, 4, 44100, 0);
                        BOX("esds", add(b, "B4 B1 B1 B2 B1 B1 B1 B1 N B4 B1 B1 B2", 0, 3, 23, 1, 0, 4, 15, 0x40, 8, 64000, 5, 2, 0x1210))))))));
        BOX("mvex", BOX("mehd", add(b, "B4 B4", 0, 3000)); BOX("trex", add(b, "B4 B4 B4 B4 N", 0, 1, 1, 1024, 8))));
    BOX("mdat", add(b, "N", 23000));
    load(b, name);
    format(name, SOTTO_CODEC_AAC, 44100, 0, 2, false, 132300, false);
    NUMBER(format.kbps, 64); // the value in the file; the byte count would give 61

    name = "ALAC";
    b = fresh();
    BOX("ftyp", add(b, "S B4", "M4A ", 0));
    movie(b, true);
    BOX("mdat", add(b, "N", 3000));
    load(b, name);
    CHECK(t.format.codec == SOTTO_CODEC_ALAC && t.format.rate == 48000 && t.format.bits == 24 && t.format.lossless);
}

static void element(buf *b, u64 id, int id_size) { number(b, id, id_size, true); b->open[b->depth].kind = EBML; b->open[b->depth++].at = begin(b, EBML); }
#define EL(id_size, id, ...) do { element(b, id, id_size); __VA_ARGS__; shut(b); } while (0)
static void simple(buf *b, const char *name, const char *text) { EL(2, 0x67c8, EL(2, 0x45a3, add(b, "S", name)); EL(2, 0x4487, add(b, "S", text))); }

static void test_matroska(void) {
    const char *name = "Matroska";
    buf *b = fresh();
    EL(4, 0x1a45dfa3, EL(2, 0x4282, add(b, "S", "matroska")));
    size_t seek = 0, segment = 0, tags = 0;
    EL(4, 0x18538067,
        segment = b->n;
        EL(4, 0x114d9b74, EL(2, 0x4dbb, EL(2, 0x53ab, add(b, "B4", 0x1254c367)); EL(2, 0x53ac, seek = b->n; add(b, "B4", 0))));
        // 2000.0
        EL(4, 0x1549a966, EL(3, 0x2ad7b1, add(b, "B3", 1000000)); EL(2, 0x4489, add(b, "B8", 0x409f400000000000ull));
            EL(2, 0x7ba9, add(b, "S", "Of the file")));
        EL(4, 0x1654ae6b, EL(1, 0xae, EL(1, 0x83, add(b, "B1", 2)); EL(1, 0x86, add(b, "S", "A_VORBIS")); EL(1, 0xe1, EL(1, 0xb5, add(b, "B4", 0x472c4400));
            EL(1, 0x9f, add(b, "B1", 2)))));
        EL(4, 0x1f43b675, add(b, "N", 50000));
        tags = b->n;
        EL(4, 0x1254c367,
            EL(2, 0x7373, EL(2, 0x63c0, EL(2, 0x68ca, add(b, "B1", 50))); simple(b, "TITLE", "Record"); simple(b, "ARTIST", "Band");
                simple(b, "TITLESORT", "Record, A"); simple(b, "ARTISTSORT", "Band, The"); simple(b, "REPLAYGAIN_GAIN", "-3.5 dB");
                simple(b, "DATE_RELEASED", "1980"));
            EL(2, 0x7373, EL(2, 0x63c0, EL(2, 0x68ca, add(b, "B1", 30))); simple(b, "TITLE", "Song"); simple(b, "PART_NUMBER", "6");
                simple(b, "TITLESORT", "Song, A"); simple(b, "REPLAYGAIN_GAIN", "-5 dB"));
            EL(2, 0x7373, EL(2, 0x63c0, EL(2, 0x63c4, add(b, "B1", 9))); simple(b, "TITLE", "Chapter"))));
    size_t now = b->n;
    b->n = seek;
    add(b, "B4", (int)(tags - segment));
    b->n = now;
    load(b, name);
    format(name, SOTTO_CODEC_VORBIS, 44100, 0, 2, false, 88200, false);
    IS(SO_TITLE, "Song"); IS(SO_ALBUM, "Record"); IS(SO_ARTIST, "Band"); IS(SO_ALBUM_ARTIST, "Band"); NUMBER(track, 6); NUMBER(year, 1980);
    IS(SO_SORT_TITLE, "Song, A"); IS(SO_SORT_ALBUM, "Record, A"); IS(SO_SORT_ARTIST, "Band, The"); IS(SO_SORT_ALBUM_ARTIST, "Band, The");
    NEAR(album_gain, -3.5); NEAR(track_gain, -5);
    CHECK(last.reads == 2);
}

static void wide(buf *b, const char *s) { do add(b, "L2", *s); while (*s++); }
static size_t object(buf *b, const char *id) { add(b, "D", id, 8); add(b, "N", 8); return begin(b, ASF_SIZE); }
static void test_asf(void) {
    const char *name = "WMA";
    buf *b = fresh();
    size_t whole = object(b, "\x30\x26\xb2\x75\x8e\x66\xcf\x11"), o;
    add(b, "L4 L2", 4, 0x201);
    o = object(b, "\xa1\xdc\xab\x8c\x47\xa9\xcf\x11");
    add(b, "N L8 N L8 N", 40, 35000000ull, 8, 1500ull, 16);
    end_(b, o, ASF_SIZE);
    o = object(b, "\x91\x07\xdc\xb7\xb7\xa9\xcf\x11");
    add(b, "D N L4 N L2 L2 L4 L4 L2 L2 L2", "\x40\x9e\x69\xf8\x4d\x5b\xcf\x11", 8, 32, 18, 10, 0x161, 2, 44100, 16000, 4, 16, 0);
    end_(b, o, ASF_SIZE);
    o = object(b, "\x33\x26\xb2\x75\x8e\x66\xcf\x11");
    add(b, "L2 L2 L2 L2 L2", 10, 6, 0, 0, 0);
    wide(b, "Wind");
    wide(b, "Me");
    end_(b, o, ASF_SIZE);
    o = object(b, "\x40\xa4\xd0\xd2\x07\xe3\xd2\x11");
    add(b, "L2", 3);
    add(b, "L2", 28); wide(b, "WM/AlbumTitle"); add(b, "L2 L2", 0, 8); wide(b, "Alb");
    add(b, "L2", 32); wide(b, "WM/TrackNumber\0"); add(b, "L2 L2 L4", 3, 4, 8);
    add(b, "L2", 18); wide(b, "WM/Track"); add(b, "L2 L2 L4", 3, 4, 7);
    end_(b, o, ASF_SIZE);
    end_(b, whole, ASF_SIZE);
    add(b, "N", 4000);
    load(b, name);
    IS(SO_TITLE, "Wind"); IS(SO_ARTIST, "Me"); IS(SO_ALBUM, "Alb");
    CHECK(t.format.codec == SOTTO_CODEC_WMA && t.format.rate == 44100 && t.format.channels == 2 && t.length_ms == 2000 && !t.length_exact);
    NUMBER(format.kbps, 16); // from 4000 bytes: far from the 128 that the file claims
    add(b, "N", 27000);
    load(b, name);
    NUMBER(format.kbps, 128); // the value in the file; the byte count would give 124
}

// ---- WAV and similar formats, and the rest ----
static void test_chunks(void) {
    const char *name = "WAV";
    buf *b = fresh();
    add(b, "S", "RIFF");
    size_t whole = begin(b, LITTLE), c;
    add(b, "S S L4 L2 L2 L4 L4 L2 L2", "WAVE", "fmt ", 16, 1, 2, 48000, 288000, 6, 24);
    add(b, "S L4 N", "data", 6 * 1001, 6 * 1001);
    add(b, "S", "LIST");
    c = begin(b, LITTLE);
    add(b, "S S L4 D", "INFO", "INAM", 5, "Caf\xe9\0\0", 6);
    add(b, "S L4 D", "ITRK", 2, "8\0", 2);
    end_(b, c, LITTLE);
    end_(b, whole, LITTLE);
    load(b, name);
    format(name, SOTTO_CODEC_PCM, 48000, 24, 2, true, 1001, true);
    NUMBER(format.kbps, 2304);
    IS(SO_TITLE, "Café"); NUMBER(track, 8);

    name = "AIFF";
    b = fresh();
    add(b, "S", "FORM");
    whole = begin(b, BIG);
    add(b, "S S B4 B2 B4 B2 B2 B8", "AIFF", "COMM", 18, 1, 500, 16, 0x400e, 0xac44000000000000ull);
    add(b, "S B4 N", "SSND", 8 + 1000, 1008);
    add(b, "S", "ID3 ");
    c = begin(b, BIG);
    size_t tag = id3(b, 3, 0);
    frame(b, 3, "TIT2", TEXT("\0Aiff"));
    end_(b, tag, SYNCSAFE);
    end_(b, c, BIG);
    end_(b, whole, BIG);
    load(b, name);
    format(name, SOTTO_CODEC_PCM, 44100, 16, 1, true, 500, true);
    IS(SO_TITLE, "Aiff");

    name = "DSF";
    b = fresh();
    add(b, "S L8 L8 L8", "DSD ", 28ull, 0ull, (u64)(28 + 52 + 12 + 8192));
    add(b, "S L8 L4 L4 L4 L4 L4 L4 L8 L4 L4", "fmt ", 52ull, 1, 0, 2, 2, 2822400, 1, 30000ull, 4096, 0);
    add(b, "S L8 N", "data", 12ull + 8192, 8192);
    tag = id3(b, 4, 0);
    frame(b, 4, "TIT2", TEXT("\0Dsf"));
    end_(b, tag, SYNCSAFE);
    load(b, name);
    format(name, SOTTO_CODEC_DSD, 2822400, 1, 2, true, 30000, true);
    NUMBER(format.kbps, 5645); // the zeros after the end are not counted
    IS(SO_TITLE, "Dsf");

    name = "DSF, its last bytes an unsynchronised picture";
    b->n = tag - 3; // the position of its version
    add(b, "B1 B1 B1", 4, 0, 0);
    tag = begin(b, SYNCSAFE);
    add(b, "S B4 B2 D D", "APIC", 13 + 13, 2, TEXT("\0image/jpeg\0\3"), "\0\xff\0\xd8\xff\0\xe0" "Photo!", 13);
    end_(b, tag, SYNCSAFE);
    load(b, name);
    check_picture(b, name, "\xff\xd8\xff\xe0" "Photo!", 10);

    // DFF, plain and compressed with DST. The engine cannot play DST. This is known from the header, or only from the
    // sound data.
    for (int dst = 0; dst < 3; dst++) {
        b = fresh();
        add(b, "S", "FRM8");
        whole = begin(b, BIG64);
        add(b, "S S B8 B4", "DSD ", "FVER", 4ull, 0x01050000);
        add(b, "S", "PROP");
        c = begin(b, BIG64);
        add(b, "S S B8 B4", "SND ", "FS  ", 4ull, 2822400);
        add(b, "S B8 B2 S", "CHNL", 10ull, 2, "SLFTSRGT");
        add(b, "S B8 S B1 S N", "CMPR", 20ull, dst == 1 ? "DST " : "DSD ", 14, "not compressed", 1);
        end_(b, c, BIG64);
        add(b, "S B8 N", dst ? "DST " : "DSD ", 8000ull, 8000);
        end_(b, whole, BIG64);
        name = dst ? "DFF with DST" : "DFF";
        if (dst) { refuse(b, name, SOTTO_NOT_SUPPORTED); continue; }
        load(b, name);
        format(name, SOTTO_CODEC_DSD, 2822400, 1, 2, true, 32000, true);
        NUMBER(format.kbps, 5645);
    }
}

static void test_others(void) {
    const char *name = "WavPack";
    buf *b = fresh();
    for (int i = 0; i < 2; i++) add(b, "S L4 L2 B1 B1 L4 L4 L4 L4 L4 N", "wvpk", 24 + 5000, 0x410, 0, 0, 44100, i * 22050, 22050, 0x04801821 & ~0x20, 0, 5000);
    ape_tag(b);
    load(b, name);
    format(name, SOTTO_CODEC_WAVPACK, 44100, 16, 2, true, 44100, true);
    check_ape(b, name);

    name = "Monkey's Audio";
    b = fresh();
    add(b, "S L2 L2 L4 N", "MAC ", 3990, 0, 52, 40);
    add(b, "L2 L2 L4 L4 L4 L2 L2 L4 N", 2000, 0, 73728, 1000, 3, 16, 2, 44100, 9000);
    ape_tag(b);
    load(b, name);
    format(name, SOTTO_CODEC_APE, 44100, 16, 2, true, 2 * 73728 + 1000, true);
    check_ape(b, name);

    name = "Musepack 7";
    b = fresh();
    add(b, "S B1 L4 L4 L2 L2 L2 L2 L4 N", "MP+", 7, 100, 0, 0, (int)(u16)-650, 0, 0, (int)(1u << 31 | 500u << 20), 4000);
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 44100, 0, 2, false, 99 * 1152 + 500, true);
    NEAR(track_gain, -6.5);
    b->p[23] = 0x80; // a last frame of 0 samples counts as a full one
    b->p[22] = 0;
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 44100, 0, 2, false, 100 * 1152, true);
    b->p[23] = 0; // not specified: the delay of the decoder is subtracted
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 44100, 0, 2, false, 100 * 1152 - 481, false);

    name = "Musepack 8";
    b = fresh();
    add(b, "S S B1 B4 B1 B2 B1 B2", "MPCK", "SH", 13, 0, 8, 0x8a00 | 0x50, 0, 0x2b10); // 10 << 7 | 0x50 samples; 48000 Hz, 2 channels
    add(b, "S B1 B1 B2 B2 B2 B2 N", "RG", 12, 1, 16000, 0, 0, 0, 4000);
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 48000, 0, 2, false, 10 * 128 + 0x50, true);
    NEAR(track_gain, 64.82 - 62.5);

    name = "True Audio";
    b = fresh();
    add(b, "S L2 L2 L2 L4 L4 N", "TTA1", 1, 2, 16, 44100, 12345, 4000);
    ape_tag(b);
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 44100, 16, 2, true, 12345, true);
    check_ape(b, name);

    name = "TAK";
    b = fresh();
    u64 rate = 44100 - 6000;
    add(b, "S B1 L3 L8 L2 L3 N", "tBaK", 1, 13, 777ull << 14 | rate << 52, (int)(rate >> 12 | 8 << 6 | 1 << 11), 0, 4000);
    load(b, name);
    format(name, SOTTO_CODEC_OTHER, 44100, 16, 2, true, 777, true);
}

// ---- Rules for text ----
static void test_rules(void) {
    static const struct { const char *in, *artist, *artists, *genre; u32 track, tracks, year;
    } rows[] = { { "ARTIST=A; B", "A; B",
                     "A\x1f"
                     "B",
                     "", 0, 0, 0 },
        { "ARTIST=A / B", "A / B",
            "A\x1f"
            "B",
            "", 0, 0, 0 },
        { "ARTIST=AC/DC", "AC/DC", "", "", 0, 0, 0 }, { "ARTIST=Earth, Wind & Fire", "Earth, Wind & Fire", "", "", 0, 0, 0 },
        { "ARTIST=A feat. B", "A feat. B", "", "", 0, 0, 0 }, { "ARTIST=  A \x01 B  ", "A B", "", "", 0, 0, 0 }, { "GENRE=(17)Rock", "", "", "Rock", 0, 0, 0 },
        { "GENRE=17", "", "", "Rock", 0, 0, 0 },
        { "GENRE=(4)Eurodisco", "", "",
            "Disco\x1f"
            "Eurodisco",
            0, 0, 0 },
        { "GENRE=(31)(39)", "", "", "Trance\x1fNoise", 0, 0, 0 },
        { "GENRE=(RX)(CR)", "", "",
            "Remix\x1f"
            "Cover",
            0, 0, 0 },
        { "GENRE=((Foo)", "", "", "(Foo)", 0, 0, 0 },
        { "GENRE=Electronic; Ambient", "", "",
            "Electronic\x1f"
            "Ambient",
            0, 0, 0 },
        { "GENRE=Rock/Pop, Folk", "", "",
            "Rock\x1fPop\x1f"
            "Folk",
            0, 0, 0 },
        { "GENRE=Hip-Hop/Rap", "", "", "Hip-Hop/Rap", 0, 0, 0 }, { "GENRE=Folk, World, & Country", "", "", "Folk, World, & Country", 0, 0, 0 },
        { "GENRE=1980", "", "", "1980", 0, 0, 0 }, { "TRACKNUMBER=3/12", "", "", "", 3, 12, 0 }, { "TRACKNUMBER=03 of 12", "", "", "", 3, 12, 0 },
        { "TRACKNUMBER=A1", "", "", "", 1, 0, 0 }, { "TRACKNUMBER=Side", "", "", "", 0, 0, 0 }, { "TRACKNUMBER=99999999999", "", "", "", 0, 0, 0 },
        { "DATE=2021-05-04", "", "", "", 0, 0, 2021 }, { "DATE=04.05.2021", "", "", "", 0, 0, 2021 }, { "DATE=20210504", "", "", "", 0, 0, 2021 },
        { "DATE=0000", "", "", "", 0, 0, 0 }, { "DATE=21", "", "", "", 0, 0, 0 }, { "ARTIST=\xc3\xa9t\xc3\xa9", "été", "", "", 0, 0, 0 },
        { "ARTIST=\xe9t\xe9", "été", "", "", 0, 0, 0 }, { "ARTIST=\xca\xe8\xed\xee, \xc3\xf0\xf3\xef\xef\xe0", "Кино, Группа", "", "", 0, 0, 0 },
        { "ARTIST=\x83T\x83N\x83\x89\x8d\xe7\x82\xad", "サクラ咲く", "", "", 0, 0, 0 },
        { "ARTIST=\xc7\xe7\xcc\xec\xd6\xdc\xbd\xdc\xc2\xd7", "晴天周杰伦", "", "", 0, 0, 0 },
        { "ARTIST=\xcb\xab\xbd\xd8\xb9\xf7 \xd6\xdc\xbd\xdc\xc2\xd7", "双截棍 周杰伦", "", "", 0, 0, 0 },
        { "ARTIST=\xbb\xe7\xb6\xfb\xc7\xd8\xbf\xe4", "사랑해요", "", "", 0, 0, 0 }, { "ARTIST=\x93Hi\x94 \x96 I\x92m", "“Hi” – I’m", "", "", 0, 0, 0 } };
    for (u32 i = 0; i < SO_LEN(rows); i++) {
        const char *name = rows[i].in;
        buf *b = fresh();
        flac_with(b, (const char *const[]){ name, NULL }, false);
        load(b, name);
        IS(SO_ARTIST, rows[i].artist); IS(SO_ARTISTS, rows[i].artists); IS(SO_GENRE, rows[i].genre);
        NUMBER(track, rows[i].track); NUMBER(tracks, rows[i].tracks); NUMBER(year, rows[i].year);
    }
    // The numbers on records (sides), and disc and track in one.
    static const struct {
        const char *in, *disc;
        u32 is_disc, track;
    } sides[] = { { "A1", NULL, 1, 1 }, { "b12", NULL, 2, 12 }, { "D", NULL, 4, 1 }, { "C2", "1", 3, 2 }, { "A2", "3/4", 3, 2 }, { "2-01", NULL, 2, 1 },
        { "1.12", NULL, 1, 12 }, { "2-05", "2", 2, 5 }, { "2-05", "3", 3, 2 }, { "2-5", NULL, 0, 2 }, { "12", NULL, 0, 12 }, { "AB1", NULL, 0, 0 },
        { "A0", NULL, 0, 0 }, { "B1x", NULL, 0, 0 }, { "3/12", NULL, 0, 3 }, { "100-01", NULL, 0, 100 }, { "2021-05-04", NULL, 0, 2021 } };
    for (u32 i = 0; i < SO_LEN(sides); i++) {
        char number[40], disc[40];
        const char *name = number;
        snprintf(number, sizeof number, "TRACKNUMBER=%s", sides[i].in);
        snprintf(disc, sizeof disc, "DISCNUMBER=%s", sides[i].disc ? sides[i].disc : "");
        buf *b = fresh();
        flac_with(b, (const char *const[]){ number, sides[i].disc ? disc : NULL, NULL }, false);
        load(b, number);
        NUMBER(track, sides[i].track); NUMBER(disc, sides[i].is_disc);
    }
    CHECK(so_tags_is_music(SO_STR("a/b.MP3")) && so_tags_is_music(SO_STR("x.flac")) && !so_tags_is_music(SO_STR("x.jpg"))
        && !so_tags_is_music(SO_STR("a/._x.mp3")) && !so_tags_is_music(SO_STR("mp3"))
          && !so_tags_is_music(SO_STR(".mp3")) && !so_tags_is_music(SO_STR("")));
}

// ---- Lyrics ----
static void lyrics(const char *name, so_str text, bool timed, const char *want) { // want: lines of the form "time|line" or "line"
    so_lyrics l;
    static char got[1 << 16];
    size_t n = 0;
    CHECK(so_lyrics_parse(text, &l) == SOTTO_OK && (!want || l.timed == timed), "%s", name);
    for (u32 i = 0; i < l.count && n < sizeof got - 2000; i++) n += (size_t)(timed ? snprintf(got + n, 1000, "%u|%s\n", l.times[i], l.lines[i])
        : snprintf(got + n, 1000, "%s\n", l.lines[i]));
    got[n] = 0;
    CHECK(!want || !strcmp(got, want), "%s:\n%s", name, got);
    so_free((void *)l.lines);
    for (u64 k = 1; k < 5; k++) {
        so_fail_alloc(k);
        i32 result = so_lyrics_parse(text, &l);
        so_fail_alloc(0);
        CHECK(result == SOTTO_OK || (result == SOTTO_NO_MEMORY && !l.lines), "%s", name);
        so_free((void *)l.lines);
    }
}

static void test_lyrics(void) {
    lyrics("simple", SO_STR("[ti:Song]\n[ar: Me]\n[00:01.00]One\n[00:02.50]Two\n"), true, "1000|One\n2500|Two\n");
    lyrics("forms of time", SO_STR("[0:01]a\n[00:02.5]b\n[00:03.123]c\n[00:04:50]d\n[00:05,60]e\n[100:00.00]f\n[1:00:00.00]g\n[ 00:06.00 ]h"), true,
        "1000|a\n2500|b\n3123|c\n4500|d\n5600|e\n6000|h\n3600000|g\n6000000|f\n");
    lyrics("several times, wrong order", SO_STR("[00:10.00][00:01.00]Chorus\r\n[00:05.00] Verse \r\n"), true, "1000|Chorus\n5000|Verse\n10000|Chorus\n");
    lyrics("offset", SO_STR("[offset:+500]\n[00:01.00]a\n[00:00.20]b"), true, "0|b\n500|a\n");
    lyrics("offset back", SO_STR("[offset: -250]\n[00:01.00]a"), true, "1250|a\n");
    lyrics("word times", SO_STR("[00:01.00]<00:01.00>One <00:01.50>word<00:02.00>\n[00:03.00][00:03.10]Two [00:03.50]words\n[00:04.00]v1: Sung <3"), true,
        "1000|One word\n3000|Two words\n3100|Two words\n4000|Sung <3\n");
    lyrics("empty lines are pauses", SO_STR("[00:01.00]a\n[00:02.00]\n[00:03.00]b"), true, "1000|a\n2000|\n3000|b\n");
    lyrics("a line without time", SO_STR("Made by nobody\n[00:01.00]a\nmore\n\n[00:03.00]b"), true, "1000|a\n1000|more\n3000|b\n");
    lyrics("plain", SO_STR("\xef\xbb\xbf\n\nOne\r\nTwo\rThree\n\n\n\n[Chorus: Ann]\n(la)\n\n"), false, "One\nTwo\nThree\n\n[Chorus: Ann]\n(la)\n");
    lyrics("all at zero is plain", SO_STR("[00:00.00]One\n[00:00.00]Two"), false, "One\nTwo\n");
    lyrics("nothing", SO_STR(""), false, "");
    lyrics("only tags", SO_STR("[ar:x]\n"), false, "");
    static char large[1 << 20];
    size_t n = 0;
    u32 count = 0;
    for (u32 i = 0; n < sizeof large - 200; i++, count += 2) n += (size_t)snprintf(large + n, 100, "[%02u:%02u.%02u][%02u:%02u.00]Line %u\n",
        i * 7919 % 5000, i % 60, i % 100, i % 90, i * 13 % 60, i);
    so_lyrics l;
    CHECK(so_lyrics_parse((so_str){ large, (u32)n }, &l) == SOTTO_OK && l.count == count && l.timed);
    for (u32 i = 1; i < l.count; i++) CHECK(l.times[i - 1] <= l.times[i]);
    so_free((void *)l.lines);
}

// ---- Inputs that once found a bug ----
static void test_crashes(void) {
#if !defined(_WIN32)
    const char *folder = getenv("SO_CRASHES") ? getenv("SO_CRASHES") : "tests/crashes/tags";
    DIR *d = opendir(folder);
    static buf b;
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[4096];
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        FILE *f = *e->d_name == '.' ? NULL : fopen(path, "rb");
        if (!f) continue;
        b.n = fread(b.p, 1, sizeof b.p, f);
        fclose(f);
        so_tags whole, pieces;
        disk one = { .b = &b }, two = { .b = &b, .pieces = true, .seed = 1 };
        so_reader r = { &one, read_disk, b.n }, s = { &two, read_disk, b.n };
        i32 result = so_tags_read(&r, &whole);
        CHECK(result == so_tags_read(&s, &pieces) && (result || same(&whole, &pieces)), "%s", path);
        CHECK(one.reads < 4100 && one.bytes < 33 << 20, "%s", path);
        so_tags_free(&whole);
        so_tags_free(&pieces);
        lyrics(path, (so_str){ (char *)b.p, (u32)b.n }, false, NULL);
    }
    if (d) closedir(d);
#endif
}

int main(void) {
    test_id3();
    test_frames();
    test_flac();
    test_names();
    test_ogg();
    test_mp4();
    test_matroska();
    test_asf();
    test_chunks();
    test_others();
    test_rules();
    test_lyrics();
    test_crashes();
    so_tags_free(&t);
    return test_end("tags");
}
