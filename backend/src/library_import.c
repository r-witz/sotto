// Imports music from a scan or a server, in steps that never hold the lock for long.
//
// A file with a new name may be one we know that was moved or renamed, or that a server gave a new id. That is only
// certain when everything was seen. So new tracks that look like a known one which was not seen yet wait until the end;
// all others are added at once.
//
// A like on the wrong song is worse than a like that is lost with its file. So a file takes the row of a missing track
// only when the sound is surely the same (codec, rate, bits, channels, and the length to the millisecond; rule 4 is the
// exception) and
//   1  the size is the same, and also title and artist, or the MusicBrainz id;
//   2  the size is the same, one of them has no artist, and the title or the file name is the same, or the music is in
//      a lossless codec, where the same size says enough;
//   3  the size differs, but the MusicBrainz id is the same, or title, artist, album and number are;
//   4  the sound differs, for example a FLAC that replaced an MP3: title, artist, album and number are the same, and
//      the length is within two seconds;
//   5  as 3, but the album or the number differs, and the length is known to the millisecond, not in whole seconds;
// and only when exactly one missing track and one new file fit each other. A track in a place that could not be read
// may be missing: it counts as one that fits, but is not taken. What one rule leaves uncertain is not decided by a
// weaker one. All other files are new.
//
// Copies of a file need no guess: what the user did with a track that is gone goes to a file with the same sound, size,
// title and artist, if there is one, old or new.
//
// A known name with other tags is mostly a file that was tagged again. It is other music when the length is clearly
// different, when it surely is another missing track, or when the old music surely has another name now. That too is
// only known at the end.

#include "library_data.h"

enum { L_ALBUM, L_PLAYLIST, L_TRACK_HEARTS, L_ALBUM_HEARTS, L_PLAYLISTS }; // what is applied at the end
enum { BY_SIZE, BY_TAGS, BY_FILE, LOOKUPS };
// The time for one step of the end of an import, in ms. The last thing in a step comes on top: one track takes up to
// 1.5 M cycles, when the search index tidies up.
#define STEP_MS 0.1
// A track that waits for the end, as a record. place: the row that has its name; keep: it gets that row if nothing else
// is found; added: when the oldest copy was added.
typedef struct so_waiting { u64 at; u32 size, hash[LOOKUPS], match, place, added; bool done, unsure, keep; } so_waiting;
typedef struct so_path { u64 at; u32 size; bool spare; } so_path;
enum { P_INDEX, P_PATHS, P_SWEEP, P_CLAIM, P_MATCH, P_TAKE, P_NEW, P_LISTED, P_COPIES, P_GONE, P_LATER, P_LISTS, P_SETTLE, P_DONE };
struct so_import {
    so_library *l;
    bool whole, by_key, use_index, sorted;
    u32 calls;
    u32 rows;                   // how many there were at the beginning
    u32 *seen, *lost, *listed, *albums, album_count; // bits, by row
    u32 *head[LOOKUPS], *next[LOOKUPS], mask, indexed, to_index;
    bool cut[LOOKUPS];          // too many rows look alike in this way to go through them all
    double began;               // when this step began
    double settle_began, settle_again; // when albums were last put together, and from when on that may be done again
    bool settling;
    char **text; u32 texts, text_room; u32 text_size, text_most; // paths, waiting tracks, playlists: in pieces, so that growing never copies much
    so_path *path; u32 paths, path_room;
    so_waiting **wait; u32 waits, wait_room, checked; // in pieces of 1024
    struct { u64 at; u32 size; u8 what; } *later; u32 laters, later_room;
    u32 *hearts, *of_server, heart_count, heart_rows, heart_at, heart_phase; // the likes a server listed, as rows and as bits
    bool all_playlists;
    u32 *gone; u32 gones, gone_room, swept; // the first ones, up to swept, are in order
    u32 *claim;                 // for each row, the waiting track that claims it, plus 1; UINT32_MAX or LONG_GONE: more than one may
    u32 phase, at, level;
    u32 *kept; u32 kepts, kept_room; // playlists that the server still has
    sotto_scan_state counts;
    char *clean; u32 clean_room;
    i32 problem;
};

static inline so_waiting *waiting(const so_import *m, u32 i) { return &m->wait[i / 1024][i % 1024]; }
static inline bool has(const u32 *bits, u32 i) { return bits && bits[i / 32] >> i % 32 & 1; }
static void set_bit(u32 *bits, u32 i) { if (bits) bits[i / 32] |= 1u << i % 32; }
#define PIECE (1u << 18)
static u64 keep_text(so_import *m, const void *bytes, u32 size) { // where it is; UINT64_MAX: no memory
    if (!m->texts || m->text_most - m->text_size < size) {
        u32 room = SO_MAX(PIECE, size);
        char *p = so_reserve(&m->text, &m->text_room, (u64)m->texts + 1) ? so_resize(NULL, room, 1) : NULL;
        if (!p) return UINT64_MAX;
        m->text[m->texts++] = p;
        m->text_size = 0;
        m->text_most = room;
    }
    if (size) memcpy(m->text[m->texts - 1] + m->text_size, bytes, size);
    m->text_size += size;
    return (u64)(m->texts - 1) << 32 | (m->text_size - size);
}
static inline const char *kept(const so_import *m, u64 at) { return m->text[at >> 32] + (u32)at; }

so_import *so_import_begin(so_library *l, bool whole) {
    so_import *m = l->broken ? NULL : so_alloc(1, sizeof *m);
    if (!m) return NULL;
    m->l = l;
    m->whole = whole;
    m->rows = m->to_index = so_count(l, TRACKS);
    l->importing = true;
    l->touched.count = 0;
    m->seen = so_alloc(m->rows / 32 + 1, 4);
    if (!m->seen) { l->importing = false; so_free(m); return NULL; }
    return m;
}
void so_import_by_key(so_import *m) { m->by_key = true; }
static void add_path(so_import *m, so_str path, bool spare) {
    while (path.size > 1 && (path.at[path.size - 1] == '/' || path.at[path.size - 1] == '\\')) path.size--;
    u64 at = keep_text(m, path.at, path.size);
    if (at == UINT64_MAX || !so_reserve(&m->path, &m->path_room, (u64)m->paths + 1)) { m->problem = SOTTO_NO_MEMORY; return; } // then nothing is removed
    m->path[m->paths++] = (so_path){ at, path.size, spare };
}
u32 so_import_added(const so_import *m) { return m->counts.added; }
void so_import_folder(so_import *m, so_str folder_) { add_path(m, folder_, false); }
void so_import_spare(so_import *m, so_str path) { add_path(m, path, true); }

// ---- One track ----
static so_str clean_one(so_import *m, u32 *at, so_str s, bool list) {
    char *out = m->clean + *at;
    u32 size = 0;
    for (u32 i = 0; i < s.size && size < 1000;) { // each entry of a list on its own
        u32 end = i;
        while (end < s.size && !(list && s.at[end] == '\x1f')) end++;
        u32 n = so_text_clean((so_str){ s.at + i, end - i }, out + size + (size ? 1 : 0), 1000 - size);
        if (n) { if (size) out[size++] = '\x1f'; size += n; }
        i = end + 1;
    }
    *at += size;
    return (so_str){ out, size };
}
static so_str until_zero(so_str s, u32 most) {
    const char *zero = s.size ? memchr(s.at, 0, s.size) : NULL;
    if (zero) s.size = (u32)(zero - s.at);
    return s.size > most ? (so_str){ s.at, 0 } : s;
}
static so_str title_from_file(so_import *m, u32 *at, so_track_in *t) { // "01 - Name.flac" gives "Name", and the number
    so_str in, file;
    so_folder_of(t->key, &in, &file);
    char name_[1000];
    u32 n = 0, dot = file.size, i = 0;
    while (dot > 1 && file.at[dot - 1] != '.') dot--;
    if (dot > 1) file.size = dot - 1;
    bool coded = memchr(t->key.at, '%', t->key.size) && !memchr(t->key.at, ' ', t->key.size);
    for (u32 k = 0; k < file.size && n < sizeof name_; k++) {
        char c = file.at[k], hex[3] = { 0 };
        if (coded && c == '%' && k + 2 < file.size) {
            memcpy(hex, file.at + k + 1, 2);
            u32 v = 0;
            for (u32 d = 0; d < 2; d++) {
                char h = (char)(hex[d] | 32);
                v = v * 16 + (u32)(h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : 256);
            }
            if (v && v < 256) { c = (char)v; k += 2; }
        }
        name_[n++] = c == '_' ? ' ' : c;
    }
    while (i < n && i < 3 && name_[i] >= '0' && name_[i] <= '9') i++;
    u32 digits = i;
    while (i < n && strchr(" .-)", name_[i])) i++;
    if (digits && i > digits && i < n) {
        if (!t->number) for (u32 k = 0; k < digits; k++) t->number = t->number * 10 + (u32)(name_[k] - '0');
    } else i = 0;
    so_str s = clean_one(m, at, (so_str){ name_ + i, n - i }, false);
    return s.size ? s : SO_STR("?");
}
static bool clean_track(so_import *m, const so_track_in *in, so_track_in *t) {
    if (!so_reserve(&m->clean, &m->clean_room, 14 * 1001)) return false;
    *t = *in;
    u32 at = 0;
    so_str *one[] = { &t->title, &t->artist, &t->album, &t->album_artist, &t->label, &t->sort_title, &t->sort_artist, &t->sort_album, &t->sort_album_artist };
    for (u32 i = 0; i < SO_LEN(one); i++) *one[i] = clean_one(m, &at, *one[i], false);
    t->artists = clean_one(m, &at, t->artists, true);
    t->genre = clean_one(m, &at, t->genre, true);
    so_str *id[] = { &t->album_key, &t->artist_key, &t->mb_track, &t->mb_album, &t->mb_album_artist };
    for (u32 i = 0; i < SO_LEN(id); i++) *id[i] = until_zero(*id[i], 1000);
    t->cover = until_zero(t->cover, 32768);
    t->lyrics = until_zero(t->lyrics, 1u << 20);
    if (!t->title.size) t->title = title_from_file(m, &at, t);
    return true;
}

static u32 hash_of(const so_import *m, u32 kind, so_str title, so_str artist_, so_str file, u32 size, u32 length) {
    char a[SO_FOLD_ROOM(1000)];
    (void)m;
    if (kind == BY_SIZE) return so_mix(size, 1);
    if (kind == BY_FILE) return so_mix(so_hash_of(file), length);
    u32 n = so_text_fold((so_str){ title.at, SO_MIN(title.size, 1000u) }, a, sizeof a, NULL), first = so_hash_of((so_str){ a, n });
    n = so_text_fold((so_str){ artist_.at, SO_MIN(artist_.size, 1000u) }, a, sizeof a, NULL);
    u32 skip = n > 4 && !memcmp(a, "the ", 4) ? 4 : 0;
    return so_mix(first, so_hash_of((so_str){ a + skip, n - skip }));
}
static void row_hashes(const so_import *m, u32 r, u32 out[LOOKUPS]) {
    const so_library *l = m->l;
    const so_track *t = track(l, r);
    so_str in, file;
    so_folder_of(text_of(l, t->key), &in, &file);
    for (u32 k = 0; k < LOOKUPS; k++) out[k] = hash_of(m, k, text_of(l, t->title), text_of(l, name(l, t->name)->text), file, more(l, r)->size,
        more(l, r)->file_length);
}
static void track_hashes(const so_import *m, const so_track_in *t, u32 out[LOOKUPS]) {
    bool given;
    so_str in, file, first = so_main_artist(t, &given);
    so_folder_of(t->key, &in, &file);
    for (u32 k = 0; k < LOOKUPS; k++) out[k] = hash_of(m, k, t->title, first, file, (u32)t->size, t->length_ms);
}

static bool has_artist(const so_library *l, u32 r) { return name(l, track(l, r)->name)->text; }
// A row may have lost a word for "no album", and the number of the disc in the title.
static bool same_album_text(so_str a, so_str b) {
    so_disc_of(&a);
    so_disc_of(&b);
    return so_str_same(so_is_no_album(a) ? SO_STR("") : a, so_is_no_album(b) ? SO_STR("") : b);
}

// Which of the rules above makes a track fit a row we have: 1 to LEVELS, or 0 for none.
#define LEVELS 5u
static u32 fit(const so_import *m, const so_track_in *t, const u32 hash[LOOKUPS], u32 r) {
    const so_library *l = m->l;
    const so_track *x = track(l, r);
    const so_format *f = format(l, x->format);
    u32 was = more(l, r)->file_length, apart = was > t->length_ms ? was - t->length_ms : t->length_ms - was;
    bool sound = !apart && f->codec == t->format.codec && f->rate == t->format.rate && f->bits == SO_MIN(t->format.bits, 255u)
        && f->channels == SO_MIN(t->format.channels, 255u);
    if (!was || !t->length_ms || apart > 2000 || (!sound && x->number != t->number)) return 0;
    u32 theirs[LOOKUPS];
    row_hashes(m, r, theirs);
    bool given, artist_ = so_main_artist(t, &given).size, both = artist_ && has_artist(l, r), tags = theirs[BY_TAGS] == hash[BY_TAGS];
    if (!sound) return both && tags && t->number && !so_is_no_album(t->album) && same_album_text(text_of(l, part(l, x->part)->title), t->album) ? 4 : 0;
    bool size = t->size && more(l, r)->size == (u32)t->size, id = t->mb_track.size && more(l, r)->mb == (so_hash_of(t->mb_track) | 1);
    bool packed = f->codec == SOTTO_CODEC_FLAC || f->codec == SOTTO_CODEC_ALAC || f->codec == SOTTO_CODEC_WAVPACK || f->codec == SOTTO_CODEC_APE;
    if (size && ((both && tags) || id)) return 1;
    if (size && !both && (tags || packed || theirs[BY_FILE] == hash[BY_FILE])) return 2;
    if (id) return 3;
    if (!both || !tags) return 0;
    // A song may be on two albums.
    return x->number == t->number && same_album_text(text_of(l, part(l, x->part)->title), t->album) ? 3 : t->length_ms % 1000 ? 5 : 0;
}

static bool index_some(so_import *m) { // true: there is more to do
    so_library *l = m->l;
    if (!m->mask) {
        u32 size = 16;
        while (size < m->to_index) size *= 2;
        for (u32 k = 0; k < LOOKUPS * 2; k++) { // one table in each call, because making them all takes most of a millisecond
            u32 **table = k < LOOKUPS ? &m->head[k] : &m->next[k - LOOKUPS];
            if (*table) continue;
            if (!(*table = so_alloc(k < LOOKUPS ? size : m->to_index, 4))) { m->problem = SOTTO_NO_MEMORY; return false; }
            return true;
        }
        m->mask = size - 1;
        return true;
    }
    for (u32 n = 0; n < 200 && m->indexed < m->to_index; n++) {
        u32 r = m->indexed++, h[LOOKUPS];
        if (!track(l, r)->part) continue;
        row_hashes(m, r, h);
        for (u32 k = 0; k < LOOKUPS; k++) { m->next[k][r] = m->head[k][h[k] & m->mask]; m->head[k][h[k] & m->mask] = r; }
    }
    return m->indexed < m->to_index;
}
// Goes through the rows that may be this track.
#define EACH_LIKE(m, w, r) for (u32 k_ = 0; k_ < LOOKUPS && (m)->mask; k_++) \
    for (u32 r = (m)->head[k_][(w)->hash[k_] & (m)->mask], left_ = 64; r && (left_ || !((m)->cut[k_] = true)); r = (m)->next[k_][r], left_--)

static so_track_in waiting_track(const so_import *m, const so_waiting *w) {
    so_track_in t;
    so_bytes b = { (const u8 *)kept(m, w->at), (const u8 *)kept(m, w->at) + w->size };
    so_decode(&b, &t);
    return t;
}
static bool may_be_known(so_import *m, const so_waiting *w) { // a row that was not seen yet looks like it
    so_track_in t = waiting_track(m, w);
    memset(m->cut, 0, sizeof m->cut);
    EACH_LIKE(m, w, r) if (r != w->place && !has(m->seen, r) && fit(m, &t, w->hash, r)) return true;
    return m->cut[BY_SIZE] || m->cut[BY_TAGS];
}

// A clock that was ahead may have given a row a date in the future, which would keep it first in "Added" until then.
// Such a row gets the date of today. If it is the present clock that is wrong, it is mostly years behind, before this
// code was written: then nothing is changed. A date from a server is left alone.
#define WRITTEN 1798156800 // 25 December 2026
static bool is_to_come(const so_library *l, u32 row, i64 given) {
    i64 now = so_date();
    return now >= WRITTEN && track(l, row)->added > now + 86400 && given <= now + 86400;
}
static i32 put_track(so_import *m, u32 row, const so_track_in *t, u32 oldest) { // oldest: an earlier date for it, or 0
    so_library *l = m->l;
    so_track_in own = *t;
    // In a rebuilt library nobody knows whether this answer of the server is old, so what the user did stays. The next
    // scan takes it, if the server still says so.
    if (row && (so_waits(l, row) || !more(l, row)->record)) { own.liked = -1; t = &own; }
    i64 now = t->added > 0 ? t->added : so_date();
    u32 added = SO_MIN((u32)SO_MIN(now, (i64)UINT32_MAX), oldest ? oldest : UINT32_MAX), size;
    // A row keeps its date. The record must hold it too, in case the row itself is lost.
    if (row && track(l, row)->added && !is_to_come(l, row, t->added)) added = track(l, row)->added;
    so_record(l, R_TRACK);
    so_record_number(l, row ? row : so_count(l, TRACKS));
    so_record_number(l, added);
    size = l->record_size;
    so_encode(l, t);
    u32 hash = so_hash_of((so_str){ (const char *)l->record + size, l->record_size - size });
    if (!so_record_end(l)) return SOTTO_NO_MEMORY;
    u32 parts = so_count(l, PARTS);
    if (!(row = so_put_track(l, row, t, added))) return SOTTO_NO_MEMORY;
    more_edit(l, row)->record = hash;
    // A new album came with it. This says which number it got, in case the records before this one are lost.
    if (parts < so_count(l, PARTS) && !part(l, parts)->set) {
        so_record(l, R_ASSIGN);
        so_record_number(l, parts);
        so_record_number(l, part(l, parts)->album);
        so_record_number(l, row);
        if (!so_record_end(l)) return SOTTO_NO_MEMORY;
    }
    return SOTTO_OK;
}
static void come_back(so_library *l, u32 t) {
    so_record(l, R_BACK);
    so_record_number(l, t);
    if (so_record_end(l)) so_link(l, t);
}

bool so_import_keep(so_import *m, so_str key, u64 size, i64 modified) {
    so_library *l = m->l;
    u32 t = so_track_with_key(l, key);
    if (!t || more(l, t)->stamp != so_stamp_of(size, modified) || l->broken || is_to_come(l, t, 0)) return false; // read it again
    if (t < m->rows) set_bit(m->seen, t);
    if (track(l, t)->flags & T_GONE) { come_back(l, t); m->counts.added++; so_settle_some(l, 64); }
    return true;
}

static void let_in(so_import *m, so_waiting *w) {
    so_track_in t = waiting_track(m, w);
    w->done = true;
    if (!put_track(m, 0, &t, w->added)) m->counts.added++;
}

// Small groups, so that damage to the journal only costs the group it is in.
static void small_group(so_import *m) { if (++m->calls % 64 == 0) so_library_group(m->l); }
i32 so_import_track(so_import *m, const so_track_in *in) {
    so_library *l = m->l;
    so_track_in t;
    small_group(m);
    if (!in->key.size || in->key.size > 32768 || memchr(in->key.at, 0, in->key.size)) return SOTTO_BAD_ARGUMENT;
    if (l->broken || !clean_track(m, in, &t)) return SOTTO_NO_MEMORY;
    u32 row = so_track_with_key(l, t.key);
    i32 problem = SOTTO_OK;
    so_waiting w = { 0 };
    so_record(l, 0);
    so_encode(l, &t);
    if (l->record_failed) return SOTTO_NO_MEMORY;
    // What the user does while the import runs comes first: the server may not know it yet.
    if (row && so_touched(l, 0, SOTTO_TRACK, row)) t.liked = -1;
    if (row) {
        const so_track *x = track(l, row);
        if (row < m->rows) set_bit(m->seen, row);
        if (more(l, row)->record == so_hash_of((so_str){ (const char *)l->record, l->record_size }) && !is_to_come(l, row, t.added)) {
            if (x->flags & T_GONE) { come_back(l, row); m->counts.added++; }
            return SOTTO_OK;
        }
        u32 theirs[LOOKUPS], said = more(l, row)->file_length, apart = said > t.length_ms ? said - t.length_ms : t.length_ms - said,
            codec = format(l, x->format)->codec;
        track_hashes(m, &t, w.hash);
        row_hashes(m, row, theirs);
        bool same = theirs[BY_TAGS] == w.hash[BY_TAGS] || (t.mb_track.size && more(l, row)->mb == (so_hash_of(t.mb_track) | 1));
        bool unknown = !said || !t.length_ms, near = unknown || (apart <= 1000 && (codec == t.format.codec || !codec || !t.format.codec));
        if (!m->by_key && row < m->rows && !unknown && !(same && near)) {
            m->seen[row / 32] &= ~(1u << row % 32);
            w.place = row;
            w.keep = same || near;
        } else {
            bool back = x->flags & T_GONE;
            problem = put_track(m, row, &t, 0);
            if (!problem) { if (back) m->counts.added++; else m->counts.changed++; }
            so_settle_some(l, 64);
            return problem;
        }
    } else if (m->rows <= 1 || (row = so_row_waiting(l, t.key)) || m->by_key) {
        if (row < m->rows) set_bit(m->seen, row);
        problem = put_track(m, row, &t, 0);
        m->counts.added += !problem;
        so_settle_some(l, 64);
        return problem;
    } else track_hashes(m, &t, w.hash);

    w.at = keep_text(m, l->record, l->record_size);
    w.size = l->record_size;
    if (w.at == UINT64_MAX || !so_reserve(&m->wait, &m->wait_room, (u64)m->waits / 1024 + 1)) return SOTTO_NO_MEMORY;
    if (m->waits % 1024 == 0 && !(m->wait[m->waits / 1024] = so_resize(NULL, 1024, sizeof w))) return SOTTO_NO_MEMORY;
    *waiting(m, m->waits++) = w;
    if (index_some(m) || m->problem) return SOTTO_OK;
    for (u32 n = 0; n < 4 && m->checked < m->waits; n++) {
        so_waiting *next = waiting(m, m->checked++);
        if (!next->place && !may_be_known(m, next)) let_in(m, next);
    }
    so_settle_some(l, 256);
    return SOTTO_OK;
}

// ---- Playlists and what servers say about albums: applied at the end, when all tracks are there ----
static void add_later(so_import *m, u8 what) {
    so_library *l = m->l;
    u64 at = l->record_failed ? UINT64_MAX : keep_text(m, l->record, l->record_size);
    if (at == UINT64_MAX || !so_reserve(&m->later, &m->later_room, (u64)m->laters + 1)) { m->problem = SOTTO_NO_MEMORY; return; }
    m->later[m->laters].at = at;
    m->later[m->laters].size = l->record_size;
    m->later[m->laters++].what = what;
}
void so_import_playlist(so_import *m, so_str key, so_str title, const so_str *tracks, u32 count, bool can_edit) {
    so_library *l = m->l;
    char name_[1000];
    so_record(l, 0);
    so_record_text(l, until_zero(key, 1000));
    so_record_text(l, (so_str){ name_, so_text_clean(title, name_, sizeof name_) });
    so_record_number(l, can_edit);
    for (u32 i = 0; i < count; i++) so_record_text(l, tracks[i]);
    add_later(m, L_PLAYLIST);
}
void so_import_album(so_import *m, so_str key, i32 liked, i64 added) {
    so_library *l = m->l;
    so_record(l, 0);
    so_record_text(l, until_zero(key, 1000));
    so_record_number(l, liked < 0 ? 0 : liked ? 2 : 1);
    so_record_number(l, (u64)SO_MIN(SO_MAX(added, 0), (i64)UINT32_MAX));
    add_later(m, L_ALBUM);
}
static void add_keys(so_import *m, u8 what, const so_str *keys, u32 count) {
    so_record(m->l, 0);
    for (u32 i = 0; i < count; i++) so_record_text(m->l, keys[i]);
    add_later(m, what);
}
void so_import_likes(so_import *m, u32 kind, const so_str *keys, u32 count) { add_keys(m, kind == SOTTO_ALBUM ? L_ALBUM_HEARTS : L_TRACK_HEARTS, keys, count); }
void so_import_playlists(so_import *m, const so_str *keys, u32 count) { add_keys(m, L_PLAYLISTS, keys, count); m->all_playlists = true; }
static void apply_album(so_library *l, so_bytes b) {
    u32 p = so_part_with_key(l, so_read_text(&b)), liked = (u32)so_read_number(&b), added = (u32)so_read_number(&b), a = part(l, p)->album;
    if (so_touched(l, 0, SOTTO_ALBUM, a)) liked = 0;
    if (!p || (part(l, p)->added == added && (!liked || (liked > 1) == ((album(l, a)->flags & B_LIKED) != 0)))) return;
    so_record(l, R_ALBUM);
    so_record_number(l, p);
    so_record_number(l, added);
    so_record_number(l, liked);
    so_record_text(l, text_of(l, part(l, p)->key));
    if (!so_record_end(l)) return;
    part_edit(l, p)->added = added;
    if (liked) so_set_member(l, L_SAVED, SOTTO_ALBUM, a, liked > 1);
    so_album_changed(l, a);
}
u32 so_library_playlist_of(const so_library *l, so_str key) { // also one that was deleted here, as long as that can be undone
    u32 k = so_text_known(l, key);
    if (k) for (u32 i = L_FIRST; i < l->list_count; i++) if (l->lists[i].key == k && l->lists[i].exists && l->lists[i].deleted != UINT32_MAX) return i;
    return 0;
}
static bool keep_playlist(so_import *m, u32 p) {
    if (p && so_reserve(&m->kept, &m->kept_room, (u64)m->kepts + 1)) m->kept[m->kepts++] = p; else if (p) m->problem = SOTTO_NO_MEMORY;
    return p != 0;
}
// Applies all hearts of a server in three phases: 0 reads the keys, 1 removes, 2 adds. true: there is more to do.
static bool apply_hearts(so_import *m, so_bytes b, bool of_albums) {
    so_library *l = m->l;
    u32 list = of_albums ? L_SAVED : L_LIKED, kind = of_albums ? SOTTO_ALBUM : SOTTO_TRACK;
    if (!m->hearts) {
        m->hearts = so_alloc((size_t)(b.end - b.at), 4);
        m->heart_rows = so_count(l, of_albums ? ALBUMS : TRACKS); // albums may be added between two steps
        m->of_server = so_alloc(m->heart_rows / 32 + 1, 4);
        m->heart_count = m->heart_at = m->heart_phase = 0;
        if (!m->hearts || !m->of_server) { m->problem = SOTTO_NO_MEMORY; goto done; }
    }
    if (m->heart_phase == 0) {
        b.at += m->heart_at;
        const u8 *from = b.at;
        for (u32 n = 0; b.at < b.end && n < 1000; n++) {
            so_str key = so_read_text(&b);
            u32 id = of_albums ? so_album_now(l, part(l, so_part_with_key(l, key))->album) : so_track_with_key(l, key);
            if (id && id < m->heart_rows && !has(m->of_server, id)) { set_bit(m->of_server, id); m->hearts[m->heart_count++] = id; }
        }
        m->heart_at += (u32)(b.at - from);
        if (b.at < b.end) return true;
    } else if (m->heart_phase == 1) { // hearts of tracks that are gone stay: they come back with their track
        for (u32 n = 0; m->heart_at < l->lists[list].count && n < 1000; n++) {
            const so_entry *e = &l->lists[list].entry[m->heart_at];
            u32 id = e->dead ? 0 : so_visible(l, kind, e->id);
            if (id && id < m->heart_rows && !has(m->of_server, id) && (of_albums || so_there(l, id)) && !so_touched(l, 0, kind, id)
                && so_set_heart(l, list, kind, id, false)) n += 50; else m->heart_at++;
        }
        if (m->heart_at < l->lists[list].count) return true;
    } else {
        for (u32 n = 0; m->heart_at < m->heart_count && n < 200; n++, m->heart_at++)
            if (!so_touched(l, 0, kind, m->hearts[m->heart_at])) so_set_heart(l, list, kind, m->hearts[m->heart_at], true);
        if (m->heart_at < m->heart_count) return true;
    }
    m->heart_at = 0;
    if (++m->heart_phase < 3) return true;
done:
    so_free(m->hearts);
    so_free(m->of_server);
    m->hearts = m->of_server = NULL;
    return false;
}
static void apply_playlist(so_import *m, so_bytes b) {
    so_library *l = m->l;
    so_str key = so_read_text(&b), title = so_read_text(&b);
    bool can_edit = so_read_number(&b);
    if (!key.size) return;
    u32 p = so_library_playlist_of(l, key), n = 0;
    if (p && (l->lists[p].deleted || so_touched(l, 0, SOTTO_PLAYLIST, p))) { keep_playlist(m, p); return; } // what was done here comes first
    if (!p) p = l->list_count;
    if (p == l->list_count || l->lists[p].can_edit != can_edit || !so_str_same(text_of(l, l->lists[p].title), title)) {
        so_record(l, R_PLAYLIST);
        so_record_number(l, p);
        so_record_number(l, 1u | (u32)can_edit << 1);
        so_record_text(l, title);
        so_record_text(l, key);
        if (!so_record_end(l) || !so_set_playlist(l, p, true, can_edit, title, key)) return;
    }
    keep_playlist(m, p);
    u32 *ids = so_alloc((size_t)(b.end - b.at), 4); // each key takes at least one byte
    while (ids && b.at < b.end) { u32 t = so_track_with_key(l, so_read_text(&b)); if (t) ids[n++] = t; }
    if (ids) so_replace_entries(l, p, ids, n);
    so_free(ids);
}

// ---- The end ----
static int compare_paths(const so_library *l, const void *with, u32 a, u32 b) {
    const so_import *m = with;
    const so_path *x = &m->path[a], *y = &m->path[b];
    (void)l;
    int c = memcmp(kept(m, x->at), kept(m, y->at), SO_MIN(x->size, y->size));
    return c ? c : x->size != y->size ? (x->size > y->size) - (x->size < y->size) : y->spare - x->spare;
}
static bool sort_paths(so_import *m) {
    if (m->paths < 2) return true;
    u32 *ids = so_work(m->l, (u64)m->paths * 2);
    so_path *sorted = so_alloc(m->paths, sizeof *sorted);
    if (!ids || !sorted) { so_free(sorted); return false; }
    for (u32 i = 0; i < m->paths; i++) ids[i] = i;
    so_sort(m->l, m, ids, m->paths, ids + m->paths, compare_paths);
    for (u32 i = 0; i < m->paths; i++) sorted[i] = m->path[ids[i]];
    so_free(m->path);
    m->path = sorted;
    m->path_room = m->paths;
    return true;
}
// Was the place of this file gone through? The deepest path that contains it decides. Without any path (a server),
// everything was.
static bool gone_through(const so_import *m, so_str key) {
    if (!m->paths) return true;
    for (u32 size = key.size; size; size--) {
        const char *next = key.at + size;
        bool ends = size == key.size || *next == '/' || *next == '\\' || next[-1] == '/'
            || (key.size - size > 2 && next[0] == '%' && next[1] == '2' && (next[2] | 32) == 'f');
        if (!ends) continue;
        u32 low = 0, high = m->paths;
        while (low < high) {
            u32 middle = (low + high) / 2;
            const so_path *p = &m->path[middle];
            int c = memcmp(kept(m, p->at), key.at, SO_MIN(p->size, size));
            if (c < 0 || (!c && p->size < size)) low = middle + 1; else high = middle;
        }
        if (low < m->paths && m->path[low].size == size && !memcmp(kept(m, m->path[low].at), key.at, size)) return !m->path[low].spare;
    }
    return false;
}

static u32 alike(so_str a, so_str b) { // of two paths: how much is the same at the end, then at the beginning
    u32 end = 0, begin = 0, most = SO_MIN(a.size, b.size);
    while (end < most && a.at[a.size - 1 - end] == b.at[b.size - 1 - end]) end++;
    while (begin < most && a.at[begin] == b.at[begin]) begin++;
    return end * 65536u + SO_MIN(begin, 65535u);
}
static bool is_missing(const so_import *m, u32 r) { return track(m->l, r)->flags & T_GONE || has(m->lost, r); }
static void add_gone(so_import *m, u32 r) {
    if (!so_reserve(&m->gone, &m->gone_room, (u64)m->gones + 1)) { m->problem = SOTTO_NO_MEMORY; return; }
    m->gone[m->gones++] = r;
    set_bit(m->lost, r);
}
#define LONG_GONE (UINT32_MAX - 1) // a claim: several files may be this row, which was gone before this import
// Gone before this import, so not one that lost its name just now.
static bool is_long_gone(const so_import *m, u32 r) { return track(m->l, r)->flags & T_GONE && (!has(m->lost, r) || m->claim[r] == LONG_GONE); }
// Looks for the one row that a waiting track is, by the rule of this level. If that is not certain, no other file gets
// these rows either.
static void find_match(so_import *m, u32 at, u32 level) {
    so_library *l = m->l;
    so_waiting *w = waiting(m, at);
    so_track_in t = waiting_track(m, w);
    u32 found = 0, before = 0;
    bool several = false;
    memset(m->cut, 0, sizeof m->cut);
    EACH_LIKE(m, w, r) {
        if (r == found || r == before || has(m->seen, r) || fit(m, &t, w->hash, r) != level) continue;
        if (is_long_gone(m, r)) { several |= before || m->claim[r]; before = r; continue; } // only if none went missing now
        w->unsure |= found || !is_missing(m, r) || m->claim[r];
        found = r;
    }
    if (!found) { found = before; w->unsure |= several; }
    // Each rule only has to see all the rows that it could take. An audiobook may be cut into hundreds of files of the
    // same size: then the tags tell them apart.
    w->unsure |= level == 2 ? m->cut[BY_SIZE] : m->cut[BY_TAGS] || (level == 1 && !found && t.mb_track.size && m->cut[BY_SIZE]);
    if (!w->unsure) { if (found) { w->match = found; m->claim[found] = at + 1; } return; }
    EACH_LIKE(m, w, r) if (!has(m->seen, r) && fit(m, &t, w->hash, r) == level) {
        m->claim[r] = is_long_gone(m, r) ? LONG_GONE : UINT32_MAX;
        if (level > 1) continue;
        w->added = w->added ? SO_MIN(w->added, track(l, r)->added) : track(l, r)->added;
        // What the user did with the old track may go to this one.
        if (track(l, r)->flags & T_GONE && !has(m->lost, r)) { add_gone(m, r); m->use_index |= track(l, r)->plays; }
    }
}
static u32 find_twin(so_import *m, u32 r) { // the same file elsewhere, for one that is gone: the one with the most similar path
    const so_library *l = m->l;
    so_waiting w = { 0 };
    const so_track *x = track(l, r);
    so_str key = text_of(l, x->key), best_key = { 0 };
    u32 best = 0, points = 0;
    if (!has_artist(l, r) || !more(l, r)->size || !more(l, r)->file_length) return 0;
    row_hashes(m, r, w.hash);
    EACH_LIKE(m, &w, o) {
        const so_track *y = track(l, o);
        if (o == r || o == best || !so_there(l, o) || (o < m->rows && has(m->lost, o) && !has(m->seen, o))) continue;
        if (more(l, o)->size != more(l, r)->size || y->format != x->format || more(l, o)->file_length != more(l, r)->file_length || !has_artist(l, o)) continue;
        u32 theirs[LOOKUPS], p = alike(key, text_of(l, y->key));
        row_hashes(m, o, theirs);
        if (theirs[BY_TAGS] != w.hash[BY_TAGS]) continue;
        so_str k = text_of(l, y->key);
        int c = best ? memcmp(k.at, best_key.at, SO_MIN(k.size, best_key.size)) : 0;
        if (!best || p > points || (p == points && (c < 0 || (!c && k.size < best_key.size)))) { best = o; points = p; best_key = k; }
    }
    return best;
}

#ifdef SO_TEST
// For tests: a step ends after this many things instead of by the clock, so that a run can be repeated exactly. 0: by
// the clock.
u32 so_import_every;
static bool over(const so_import *m, u32 things) { return so_import_every ? things >= so_import_every : so_now() - m->began >= STEP_MS; }
#else
static bool over(const so_import *m, u32 things) { (void)things; return so_now() - m->began >= STEP_MS; }
#endif
static void settle(so_import *m) {
    so_library *l = m->l;
    u32 n = 0;
    do so_settle_some(l, 64); while ((l->families.count | l->albums.count | l->artists.count) && !l->broken && !over(m, ++n));
}
static bool next_phase(so_import *m) { m->phase++; m->at = 0; return true; }
// A step changes tracks or settles what earlier ones changed, never both: together they would take too long. Thousands
// of tracks in one album, or in one folder without an album, are sorted all together, which is slow. Then changes go on
// for as long as that took: settling after every few of them would never end.
static bool settle_first(so_import *m) {
    so_library *l = m->l;
    if (!(l->families.count | l->albums.count | l->artists.count)) { m->settling = false; return false; }
    bool wait = m->phase != P_TAKE && m->phase != P_NEW && m->phase != P_GONE;
    if (!wait) wait = m->began < m->settle_again;
#ifdef SO_TEST
    if (so_import_every) wait = m->at / so_import_every % 3;
#endif
    if (wait && m->at && !m->settling) return false; // a phase begins with everything settled
    if (!m->settling) m->settle_began = m->began;
    m->settling = true;
    settle(m);
    double now = so_now();
    m->settle_again = now + (now - m->settle_began);
    return true;
}
// ---- The steps: one function for each phase. Each does as much as time allows, and is called again until it moves on
// ----
#define SOME(count) for (u32 from_ = m->at; m->at < (count) && (m->at == from_ || !over(m, m->at - from_)); m->at++)
#define DONE_WITH(count) return m->at < (count) || next_phase(m)
// Sorts the paths that were gone through, and marks the rows whose name was taken by other music.
static bool look_at_paths(so_import *m, bool ok) {
    so_library *l = m->l;
    bool sweep = ok && m->whole;
    if (!m->lost && ((sweep && !sort_paths(m)) || !(m->lost = so_alloc(m->rows / 32 + 1, 4)))) {
        m->problem = SOTTO_NO_MEMORY;
        m->phase = P_LISTED;
        return true;
    }
    SOME(m->waits) { // a row that was gone before stays unmarked: find_match() still has to put it on the list
        u32 r = waiting(m, m->at)->place;
        if (r && !(track(l, r)->flags & T_GONE)) set_bit(m->lost, r);
    }
    if (m->at < m->waits) return true;
    if (sweep) return next_phase(m);
    m->phase = P_CLAIM;
    m->at = 0;
    return true;
}
static bool find_gone(so_import *m) {
    so_library *l = m->l;
    SOME(m->rows) {
        if (!so_there(l, m->at) || has(m->seen, m->at) || !gone_through(m, text_of(l, track(l, m->at)->key))) continue;
        add_gone(m, m->at);
        m->use_index |= track(l, m->at)->plays;
        if (m->problem) { m->phase = P_LATER; m->at = m->gones = 0; return true; }
    }
    m->swept = m->gones;
    DONE_WITH(m->rows);
}
// Notes which tracks are in a list, or on an album in a list.
static bool look_for_listed(so_import *m) {
    so_library *l = m->l;
    if (m->problem) m->gones = 0;
    if (m->gones && !m->albums) m->albums = so_alloc((m->album_count = so_count(l, ALBUMS)) / 32 + 1, 4);
    if (m->gones && !m->listed && (!(m->listed = so_alloc(m->rows / 32 + 1, 4)) || !m->albums)) { m->problem = SOTTO_NO_MEMORY; return next_phase(m); }
    SOME(l->list_count) for (u32 i = 0; i < l->lists[m->at].count && m->gones; i++) {
        const so_entry *e = &l->lists[m->at].entry[i];
        if (e->kind == SOTTO_TRACK && e->id < m->rows) { set_bit(m->listed, e->id); m->use_index = true; }
        u32 a = e->kind == SOTTO_ALBUM ? so_album_now(l, e->id) : 0;
        if (a && a < m->album_count) { set_bit(m->albums, a); m->use_index = true; }
    }
    DONE_WITH(l->list_count);
}
static bool begin_claims(so_import *m) {
    if (!m->waits) { m->phase = P_LISTED; return true; }
    if (!m->claim && !(m->claim = so_alloc(m->rows, 4))) { m->problem = SOTTO_NO_MEMORY; m->phase = P_NEW; return true; }
    m->level = 1;
    return next_phase(m);
}
static bool match_some(so_import *m) {
    SOME(m->waits) if (!waiting(m, m->at)->done && !waiting(m, m->at)->unsure) find_match(m, m->at, m->level);
    DONE_WITH(m->waits);
}
static bool take_matches(so_import *m) {
    so_library *l = m->l;
    SOME(m->waits) {
        so_waiting *w = waiting(m, m->at);
        if (w->done || !w->match) continue;
        if (m->claim[w->match] != m->at + 1) { w->unsure = true; w->match = 0; continue; }
        so_track_in t = waiting_track(m, w);
        w->done = true;
        set_bit(m->seen, w->match);
        if (so_touched(l, 0, SOTTO_TRACK, w->match)) t.liked = -1;
        if (!put_track(m, w->match, &t, 0)) m->counts.changed++;
    }
    if (m->at < m->waits) return true;
    if (++m->level <= LEVELS) { m->phase = P_MATCH; m->at = 0; return true; }
    return next_phase(m);
}
static bool take_new(so_import *m, bool ok) {
    so_library *l = m->l;
    bool sweep = ok && m->whole;
    SOME(m->waits) {
        so_waiting *w = waiting(m, m->at);
        if (w->done) continue;
        // Not everything was seen: a track that may be a known one is left for the next time.
        if (!sweep && (!ok || may_be_known(m, w))) continue;
        if (w->keep && !has(m->seen, w->place)) { // it was only tagged again
            so_track_in t = waiting_track(m, w);
            bool back = track(l, w->place)->flags & T_GONE;
            w->done = true;
            set_bit(m->seen, w->place);
            if (so_touched(l, 0, SOTTO_TRACK, w->place)) t.liked = -1;
            if (!put_track(m, w->place, &t, 0)) { if (back) m->counts.added++; else m->counts.changed++; }
        } else {
            // Its name was taken. A copy elsewhere may get what the user did with it.
            if (w->place && !has(m->seen, w->place) && (!sweep || track(l, w->place)->flags & T_GONE)) add_gone(m, w->place);
            let_in(m, w);
        }
    }
    DONE_WITH(m->waits);
}
// Puts the new tracks into the index too, to find copies among them.
static bool index_copies(so_import *m) {
    so_library *l = m->l;
    if (m->gones > m->swept && !m->sorted) { // sorts them by row
        u32 words = m->rows / 32 + 1, n = 0, *bits = so_work(l, words);
        if (bits) {
            memset(bits, 0, words * sizeof *bits);
            for (u32 i = 0; i < m->gones; i++) set_bit(bits, m->gone[i]);
            for (u32 i = 0; i < words; i++) for (u32 left = bits[i]; left; left &= left - 1) m->gone[n++] = i * 32 + (u32)__builtin_ctz(left);
            m->gones = n;
        }
        m->sorted = true;
    }
    if (m->use_index && m->gones && !m->problem) {
        u32 count = so_count(l, TRACKS);
        if (m->to_index < count) {
            for (u32 k = 0; k < LOOKUPS && m->mask; k++) {
                u32 *p = so_resize(m->next[k], count, 4);
                if (!p) { m->problem = SOTTO_NO_MEMORY; return true; }
                m->next[k] = p;
            }
            m->to_index = count;
        }
        if (index_some(m)) return true;
    }
    return next_phase(m);
}
static bool take_gone_out(so_import *m) {
    so_library *l = m->l;
    u32 n = 0, end = SO_MIN(m->at + 4, m->gones); // only a few, because removing them does not look at the clock
    for (u32 i = m->at; i < end; i++) { // likes and plays go to a copy, if there is one
        if (i > m->at && over(m, i - m->at)) { end = i; break; }
        u32 r = m->gone[i], twin;
        u32 a = part(l, track(l, r)->part)->album;
        if (has(m->seen, r) || (!has(m->listed, r) && !track(l, r)->plays && !(a < m->album_count && has(m->albums, a))) || !(twin = find_twin(m, r)))
            continue;
        so_record(l, R_TWIN);
        so_record_number(l, r);
        so_record_number(l, twin);
        if (so_record_end(l)) so_replace_track(l, r, twin);
    }
    so_record(l, R_GONE);
    for (u32 i = m->at; i < end; i++) if (!has(m->seen, m->gone[i]) && so_there(l, m->gone[i])) { so_record_number(l, m->gone[i]); n++; }
    l->record_type = n ? l->record_type : 0;
    if (n && so_record_end(l)) for (u32 i = m->at; i < end; i++) if (!has(m->seen, m->gone[i]) && so_there(l, m->gone[i])) {
        so_unlink(l, m->gone[i]);
        m->counts.removed++;
    }
    m->at = end;
    DONE_WITH(m->gones);
}
static bool apply_later(so_import *m, bool ok) {
    so_library *l = m->l;
    SOME(m->laters) {
        so_bytes b = { (const u8 *)kept(m, m->later[m->at].at), (const u8 *)kept(m, m->later[m->at].at) + m->later[m->at].size };
        u32 what = m->later[m->at].what;
        if (what == L_ALBUM) apply_album(l, b);
        else if (what == L_PLAYLIST) apply_playlist(m, b);
        else if (ok && what == L_PLAYLISTS) while (b.at < b.end) keep_playlist(m, so_library_playlist_of(l, so_read_text(&b)));
        else if (ok && apply_hearts(m, b, what == L_ALBUM_HEARTS)) return true;
    }
    DONE_WITH(m->laters);
}
// Removes the playlists that the server no longer has.
static bool take_playlists_out(so_import *m, bool ok) {
    so_library *l = m->l;
    for (u32 p = L_FIRST; p < l->list_count && ok && (m->whole || m->all_playlists); p++) {
        so_list *x = &l->lists[p];
        bool kept = !x->key || text(l, x->key)[0] == '+' || !so_visible(l, SOTTO_PLAYLIST, p) || so_touched(l, 0, SOTTO_PLAYLIST, p)
            || (!m->all_playlists && !gone_through(m, text_of(l, x->key)));
        for (u32 i = 0; i < m->kepts && !kept; i++) kept = m->kept[i] == p;
        if (kept) continue;
        so_record(l, R_PLAYLIST);
        so_record_number(l, p);
        so_record_number(l, (u64)x->can_edit << 1);
        so_record_text(l, text_of(l, x->title));
        so_record_text(l, text_of(l, x->key));
        if (so_record_end(l)) { x->deleted = UINT32_MAX; so_index_playlist(l, p); }
    }
    return next_phase(m);
}
static bool step(so_import *m, bool ok) {
    so_library *l = m->l;
    if (l->broken) return false;
    if (m->problem) ok = false;
    m->began = so_now();
    if (m->phase >= P_TAKE && m->phase <= P_LATER && settle_first(m)) return true;
    switch (m->phase) {
    case P_PATHS: return look_at_paths(m, ok);
    case P_SWEEP: return find_gone(m);
    case P_LISTED: return look_for_listed(m);
    case P_INDEX: return ((m->waits || m->use_index) && index_some(m)) || next_phase(m);
    case P_CLAIM: return begin_claims(m);
    case P_MATCH: return match_some(m);
    case P_TAKE: return take_matches(m);
    case P_NEW: return take_new(m, ok);
    case P_COPIES: return index_copies(m);
    case P_GONE: return take_gone_out(m);
    case P_LATER: return apply_later(m, ok);
    case P_LISTS: return take_playlists_out(m, ok);
    case P_SETTLE:
        settle(m);
        return l->families.count || l->albums.count || l->artists.count || next_phase(m);
    default: return false;
    }
}

bool so_import_step(so_import *m, bool ok) {
    bool more_ = step(m, ok);
    small_group(m);
    return more_;
}

void so_import_end(so_import *m, bool ok, sotto_scan_state *counts) {
    if (!m) return;
    while (so_import_step(m, ok)) {}
    if (ok && m->whole && !m->problem && !m->l->broken && (m->l->rebuilt || (!m->l->saved_rows && so_count(m->l, TRACKS) > 1))) {
        m->l->rebuilt = false;
        m->l->homes.count = 0;
        m->l->save_soon = true; // also after the first import: what the user does from now on should not depend on the journal alone
    }
    m->l->importing = false;
    m->l->touched.count = 0;
    if (counts) {
        counts->added = m->counts.added;
        counts->changed = m->counts.changed;
        counts->removed = m->counts.removed;
    }
    for (u32 k = 0; k < LOOKUPS; k++) { so_free(m->head[k]); so_free(m->next[k]); }
    so_free(m->seen); so_free(m->lost); so_free(m->listed);
    so_free(m->albums); for (u32 i = 0; i < m->texts; i++) so_free(m->text[i]);
    so_free(m->text); so_free(m->path); so_free(m->later);
    for (u32 i = 0; i * 1024 < m->waits; i++) so_free(m->wait[i]);
    so_free(m->wait);
    so_free(m->gone); so_free(m->claim); so_free(m->kept); so_free(m->clean); so_free(m->hearts); so_free(m->of_server);
    so_free(m);
}

bool so_library_knows_folder(so_library *l, so_str folder_, u32 *row) {
    u32 all = so_count(l, TRACKS), end = SO_MIN(*row + 4096, all);
    for (u32 r = *row; r < end; r++) {
        so_str key = text_of(l, track(l, r)->key);
        if (!(track(l, r)->flags & T_GONE) && key.size > folder_.size && !memcmp(key.at, folder_.at, folder_.size)
            && (strchr("/\\%", key.at[folder_.size]) || folder_.at[folder_.size - 1] == '/')) return true;
    }
    *row = end < all ? end : 0;
    return false;
}
void so_library_remove_folder(so_library *l, so_str folder_) {
    so_import *m = so_import_begin(l, true);
    if (!m) return;
    so_import_folder(m, folder_);
    so_import_end(m, true, NULL);
}
