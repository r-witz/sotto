// For the tests of the library: a store in memory whose records can be cut off anywhere, and short functions that make
// tracks.
#ifndef LIBRARY_STORE_H
#define LIBRARY_STORE_H
#include "../src/library_data.h"
#include <math.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct disk_part { u32 name, type; u8 *bytes; size_t size; } disk_part;
// What is on the disk. two: also keeps the previous snapshot with its records.
typedef struct disk { disk_part *section, *record; u32 sections, records, grouped, committed; bool fails; bool two; u32 lost; struct disk *before; } disk;
struct so_store { disk *d; bool older; };
struct so_snapshot { so_store *s; disk_part *section; u32 sections, cut; };
static disk *the_disk; // the disk that the next so_store_open uses
// a snapshot is finished on another thread while records are added
static pthread_mutex_t disk_lock = PTHREAD_MUTEX_INITIALIZER;

static inline disk_part part_new(u32 name, u32 type, const void *bytes, size_t size) {
    disk_part p = { name, type, aligned_alloc(64, (size + 127) / 64 * 64), size };
    if (size) memcpy(p.bytes, bytes, size);
    return p;
}
static inline void part_add(disk_part **list, u32 *count, disk_part p) {
    if (!(*count & (*count - 1))) *list = realloc(*list, SO_MAX(*count * 2, 1) * sizeof p); // NOLINT
    (*list)[(*count)++] = p;
}
static inline void parts_free(disk_part *list, u32 count) { for (u32 i = 0; i < count; i++) free(list[i].bytes); free(list); }
static inline void disk_free(disk *d) { if (d->before) { disk_free(d->before); free(d->before); } parts_free(d->section, d->sections);
    parts_free(d->record, d->records); *d = (disk){ 0 }; }
static inline disk disk_copy(const disk *d, u32 records) {
    disk n = { 0 };
    for (u32 i = 0; i < d->sections; i++) part_add(&n.section, &n.sections, part_new(d->section[i].name, 0, d->section[i].bytes, d->section[i].size));
    for (u32 i = 0; i < SO_MIN(records, d->records); i++)
        part_add(&n.record, &n.records, part_new(0, d->record[i].type, d->record[i].bytes, d->record[i].size));
    n.committed = n.grouped = n.records;
    n.two = d->two;
    if (d->before) { n.before = malloc(sizeof n); *n.before = disk_copy(d->before, UINT32_MAX); }
    return n;
}

i32 so_store_open(const char *folder, so_store **out, so_store_report *report) {
    (void)folder;
    so_store *s = calloc(1, sizeof *s);
    s->d = the_disk;
    while (s->d->records > s->d->committed) free(s->d->record[--s->d->records].bytes); // these never reached the disk
    s->d->grouped = s->d->records;
    if (!s->d->records) { free(s->d->record); s->d->record = NULL; }
    if (report) *report = (so_store_report){ .records = s->d->records, .records_lost = s->d->lost };
    *out = s;
    return SOTTO_OK;
}
void so_store_close(so_store *s) { s->d->committed = s->d->grouped = s->d->records; free(s); }
const void *so_store_section(so_store *s, u32 name, size_t *size) {
    const disk *d = s->older ? s->d->before : s->d;
    for (u32 i = 0; i < d->sections; i++) if (d->section[i].name == name) { *size = d->section[i].size; return d->section[i].bytes; }
    *size = 0;
    return NULL;
}
i32 so_store_replay(so_store *s, void (*record)(void *user, u32 type, const void *bytes, u32 size), void *user) {
    u32 n = s->d->records;
    if (s->older) for (u32 i = 0; i < s->d->before->records; i++)
        record(user, s->d->before->record[i].type, s->d->before->record[i].bytes, (u32)s->d->before->record[i].size);
    for (u32 i = 0; i < n; i++) record(user, s->d->record[i].type, s->d->record[i].bytes, (u32)s->d->record[i].size);
    return SOTTO_OK;
}
i32 so_store_refuse(so_store *s, so_store_report *report) {
    if (report) *report = (so_store_report){ .records = s->d->records, .from_backup = true };
    s->older = !s->older && s->d->before;
    return s->older ? SOTTO_OK : SOTTO_NOT_FOUND;
}
void so_store_release(so_store *s) { (void)s; }
bool so_store_leave(so_store *s) { (void)s; return true; }
i32 so_store_add(so_store *s, u32 type, const void *bytes, u32 size) {
    if (s->d->fails) return SOTTO_NO_MEMORY;
    pthread_mutex_lock(&disk_lock);
    part_add(&s->d->record, &s->d->records, part_new(0, type, bytes, size));
    pthread_mutex_unlock(&disk_lock);
    return SOTTO_OK;
}
void so_store_group(so_store *s) { pthread_mutex_lock(&disk_lock); s->d->grouped = s->d->records; pthread_mutex_unlock(&disk_lock); }
i32 so_store_write(so_store *s, bool sync) {
    (void)sync;
    pthread_mutex_lock(&disk_lock);
    s->d->committed = s->d->grouped;
    pthread_mutex_unlock(&disk_lock);
    return SOTTO_OK;
}
i32 so_store_commit(so_store *s, bool sync) { so_store_group(s); return so_store_write(s, sync); }
i32 so_store_problem(so_store *s) { (void)s; return SOTTO_OK; }
u64 so_store_journal_bytes(so_store *s) {
    u64 n = 0;
    pthread_mutex_lock(&disk_lock);
    for (u32 i = 0; i < s->d->records; i++) n += s->d->record[i].size + 8;
    pthread_mutex_unlock(&disk_lock);
    return n;
}
i32 so_store_begin(so_store *s, so_snapshot **out) { *out = calloc(1, sizeof **out); (*out)->s = s; return SOTTO_OK; }
void so_store_cut(so_snapshot *n) { pthread_mutex_lock(&disk_lock); n->cut = n->s->d->grouped = n->s->d->records; pthread_mutex_unlock(&disk_lock); }
i32 so_store_put(so_snapshot *n, u32 name, const void *bytes, size_t size) {
    part_add(&n->section, &n->sections, part_new(name, 0, bytes, size));
    return SOTTO_OK;
}
static disk_part *old_sections; static u32 old_section_count; // the library still has these mapped
i32 so_store_finish(so_snapshot *n, bool keep) {
    disk *d = n->s->d;
    pthread_mutex_lock(&disk_lock);
    if (keep) {
        disk *old = d->before;
        d->before = NULL;
        if (old) {
            for (u32 i = 0; i < old->sections; i++) part_add(&old_sections, &old_section_count, old->section[i]);
            free(old->section);
            old->section = NULL;
            old->sections = 0;
            disk_free(old);
            free(old);
        }
        if (d->two && d->sections) {
            d->before = calloc(1, sizeof *d);
            d->before->section = d->section;
            d->before->sections = d->sections;
            for (u32 i = 0; i < n->cut; i++) part_add(&d->before->record, &d->before->records,
                part_new(0, d->record[i].type, d->record[i].bytes, d->record[i].size));
        } else {
            for (u32 i = 0; i < d->sections; i++) part_add(&old_sections, &old_section_count, d->section[i]);
            free(d->section);
        }
        d->section = n->section;
        d->sections = n->sections;
        for (u32 i = 0; i < n->cut; i++) free(d->record[i].bytes);
        disk_part *left = NULL;
        u32 count = 0;
        for (u32 i = n->cut; i < d->records; i++) part_add(&left, &count, d->record[i]);
        free(d->record);
        d->record = left;
        d->records = count;
        d->committed = d->committed > n->cut ? d->committed - n->cut : 0;
        d->grouped -= SO_MIN(d->grouped, n->cut);
    } else parts_free(n->section, n->sections);
    pthread_mutex_unlock(&disk_lock);
    free(n);
    return SOTTO_OK;
}
// Call when no library is open.
static inline void old_sections_free(void) { parts_free(old_sections, old_section_count); old_sections = NULL; old_section_count = 0; }

static inline so_library *library_open(disk *d, bool server) {
    so_library *l = NULL;
    the_disk = d;
    if (so_library_open("", server, &l, NULL)) return NULL;
    return l;
}
static inline void library_crash(so_library *l) { so_store *s = l->store; so_library_free_all(l); free(s); } // nothing more is written
// The library was read from invented data. A snapshot of it may be refused, and is then rebuilt from the plain
// sections.
static bool made_up;
static inline bool library_save(so_library *l) {
    so_library_save *w = so_library_save_begin(l);
    bool ok = w && !so_library_save_write(w);
    so_library_save_end(l, w);
    if (!ok || made_up || getenv("FAST")) return ok;
    // Everything written is read back at once, whatever music it is: a check that refuses healthy data would empty the
    // library at every start.
    disk e = disk_copy(l->store->d, 0), *was = the_disk;
    the_disk = &e;
    so_library *again = NULL;
    so_store_report r;
    i32 problem = so_library_open("", l->saves_albums, &again, &r);
    if (!problem && (r.snapshot_lost || r.from_backup || so_library_rebuilt(again) != so_library_rebuilt(l))) {
        fprintf(stderr, "a snapshot was refused: %u tracks, %u names, %u credits, %u parts\n", so_count(l, TRACKS), so_count(l, NAMES),
            so_count(l, CREDITS), so_count(l, PARTS));
        abort();
    }
    if (again) library_crash(again);
    disk_free(&e);
    the_disk = was;
    return ok;
}

static inline so_track_in track_in(const char *key, const char *title, const char *artist, const char *album) {
    return (so_track_in){ .key = so_str_of(key), .title = so_str_of(title), .artist = so_str_of(artist), .album = so_str_of(album), .here = true,
        .length_ms = 200000, .size = 1000000,
        .format = { SOTTO_CODEC_FLAC, 44100, 16, 2, 900, 1 }, .track_gain = NAN, .track_peak = NAN, .album_gain = NAN, .album_peak = NAN, .plays = -1,
            .liked = -1, .modified = 1, .added = 1700000000 };
}

// ---- All lists as text, by their content and not by their ids, so that two libraries can be compared ----
typedef struct said { char *at; size_t n, room; } said;
static inline void say(said *s, const char *format, ...) __attribute__((format(printf, 2, 3)));
static inline void say(said *s, const char *format, ...) {
    va_list v;
    if (s->room - s->n < 8192) s->at = realloc(s->at, s->room = s->room * 2 + 65536); // NOLINT
    va_start(v, format);
    s->n += SO_MIN((size_t)vsnprintf(s->at + s->n, s->room - s->n, format, v), s->room - s->n - 1);
    va_end(v);
}
static inline u32 first_of(so_library *l, u32 a) { u32 t = 0; if (a) so_album_order(l, a, &t, 1); return t; }
#define KEY(t) so_library_key(l, SOTTO_TRACK, t)
static inline void say_one(said *s, so_library *l, u32 kind, u32 id) {
    if (kind == SOTTO_TRACK) say(s, " %s", KEY(id));
    if (kind == SOTTO_ALBUM) say(s, " %s<%s>", text(l, album(l, id)->title), KEY(first_of(l, id)));
    if (kind == SOTTO_ARTIST) { sotto_artist x; so_library_artists(l, &id, 1, &x); say(s, " %s", x.name); }
    if (kind == SOTTO_PLAYLIST) { sotto_playlist x; so_library_playlists(l, &id, 1, &x); say(s, " %s", x.title); }
    if (kind == SOTTO_GENRE || kind == SOTTO_DECADE) { sotto_tile x; so_library_tiles(l, kind, &id, 1, &x);
        say(s, " %s=%u(%s)", x.name, x.albums, KEY(x.cover)); }
}
static inline void say_list(said *s, so_library *l, sotto_list *x, const char *what, u32 a, u32 b, u32 c, u32 d) {
    if (x && x->count) {
        say(s, "%s %u %u %u %u:", what, a, b, c, d);
        for (u32 i = 0; i < x->count; i++) say_one(s, l, x->kinds ? x->kinds[i] : x->kind, x->ids[i]);
        say(s, "\n");
    }
    so_free(x);
}
static inline void say_lists(said *s, so_library *l, bool dates) { // dates: also what depends on dates and plays
    static const char *const finds[] = { "", "e", "two", "love" };
    sotto_list *of[SOTTO_EVERYTHING + 1] = { 0 };
    for (u32 kind = 1; kind <= SOTTO_DECADE; kind++) of[kind] = so_library_list(l, kind, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, "");
    for (u32 what = 1; what <= SOTTO_DECADE; what++) for (u32 kind = 1; kind <= SOTTO_EVERYTHING; kind++) for (u32 i = 0;
        i < (of[kind] ? of[kind]->count : 1); i++)
        for (u32 sort = 0; sort <= SOTTO_SORT_COUNT; sort++) for (u32 filter = 0; filter < 3; filter++) for (u32 f = 0; f < SO_LEN(finds); f++) {
            if (!dates && (sort != SOTTO_SORT_NAME && (sort != SOTTO_SORT_ARTIST || what == SOTTO_ARTIST))) continue;
            // playlists, plays and downloads belong to one library only
            if (!dates && (what > SOTTO_ARTIST || (kind > SOTTO_ARTIST && kind != SOTTO_EVERYTHING) || filter == SOTTO_FILTER_HERE)) continue;
            if (what >= SOTTO_GENRE && (kind != SOTTO_EVERYTHING || sort || filter)) continue;
            if ((f || filter) && i > 4) continue;
            if (kind == SOTTO_TRACK && i > 20) continue;
            say_list(s, l, so_library_list(l, what, kind, of[kind] ? of[kind]->ids[i] : 0, sort, filter, finds[f]), "list", what << 8 | kind, i, sort,
                filter << 8 | f);
        }
    for (u32 i = 0; i < of[SOTTO_ALBUM]->count; i++) {
        sotto_album x;
        so_library_albums(l, &of[SOTTO_ALBUM]->ids[i], 1, &x);
        say(s, "album %s|%s|%s|%s|%u|%u|%u|%u|%u|%s\n", x.title, x.artist_name, x.genre, x.label, x.year, x.tracks, x.discs, x.format.codec, x.format.kbps,
            KEY(x.cover));
    }
    for (u32 i = 0; i < of[SOTTO_ARTIST]->count; i++) {
        sotto_artist x;
        so_library_artists(l, &of[SOTTO_ARTIST]->ids[i], 1, &x);
        say(s, "artist %s|%s|%u|%u|%s\n", x.name, x.genres, x.albums, x.tracks, dates ? KEY(x.cover) : ""); // the cover of the newest album
    }
    if (dates) {
        for (u32 i = 0; i < SOTTO_HOME_SECTIONS; i++) for (u32 limit = 3; limit < 30; limit += 20)
            say_list(s, l, so_library_home(l, i, limit, 0), "home", i, limit, 0, 0);
        for (u32 kind = SOTTO_ALBUM; kind <= SOTTO_ARTIST; kind++) for (u32 i = 0; i < of[kind]->count; i++)
            say_list(s, l, so_library_similar(l, kind, of[kind]->ids[i], 8), "similar", kind, i, 0, 0);
        for (u32 i = 0; i <= of[SOTTO_ARTIST]->count; i++) say_list(s, l, so_library_most_played(l, i ? of[SOTTO_ARTIST]->ids[i - 1] : 0, 7), "most", i,
            0, 0, 0);
        static const char *const words[] = { "a", "e", "love", "the", "hits", "two", "rain", "o" };
        for (u32 i = 0; i < SO_LEN(words); i++) for (u32 limit = 3; limit < 1000; limit += 900) {
            sotto_results *r = so_library_search(l, words[i], limit);
            say(s, "search %s %u:", words[i], limit);
            say_one(s, l, r->best_kind, r->best);
            const sotto_list *found[] = { &r->tracks, &r->albums, &r->artists, &r->playlists, &r->lyrics };
            for (u32 k = 0; k < 5; k++) { say(s, " |"); for (u32 j = 0; j < found[k]->count; j++) say_one(s, l, found[k]->kind, found[k]->ids[j]); }
            say(s, "\n");
            so_free(r);
        }
    }
    for (u32 kind = 1; kind <= SOTTO_DECADE; kind++) so_free(of[kind]);
}
#undef KEY
// The first line that differs, starting a little before the difference; NULL: they are the same.
static inline const char *said_differs(const said *a, const said *b) {
    static char out[2400];
    const char *p = a->at, *q = b->at;
    while (p && q && *p) {
        size_t n = strcspn(p, "\n"), m = strcspn(q, "\n"), i = 0;
        while (i < n && i < m && p[i] == q[i]) i++;
        if (i < n || i < m) {
            size_t from = i > 60 ? i - 60 : 0;
            snprintf(out, sizeof out, "%.30s...\n  %.500s\n  %.500s", p, p + from, q + from);
            return out;
        }
        p += n + 1;
        q += m + 1;
    }
    return NULL;
}

// ---- What the user made, by content: it must survive whatever happens to a snapshot ----
enum { M_LIKES = 1, M_LISTS = 2, M_PLAYS = 4, M_DATES = 8, M_NOTES = 16, M_IDS = 32, M_HERE = 64, M_PINS = 128, M_HOME = 256,
    M_ORDER = 512 /* of likes */, M_ALL = 1023, M_NO_ALBUMS = 1024 };
static inline int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
// Without the snapshot and the second copy: a file that disappeared after the last save keeps its heart and its place,
// but has no name until it is back.
static const so_library *nameless;
static inline void say_made(said *s, so_library *l, u32 what) { // by content; M_IDS: also the ids of all tracks and their albums
    #define KEY(t) text(l, track(l, t)->key)
    so_settle(l);
    for (u32 p = 0; p < l->list_count; p++) {
        const so_list *x = &l->lists[p];
        if (p == L_LIKED ? !(what & M_LIKES) : p < L_FIRST ? !(what & M_PINS) : !(what & M_LISTS) || x->deleted) continue;
        static char *line[5000];
        static u32 when[5000];
        u32 n = 0;
        for (u32 i = 0; i < x->count; i++) {
            const so_entry *e = &x->entry[i];
            if (e->dead || (what & M_NO_ALBUMS && (e->kind == SOTTO_ALBUM || e->kind == SOTTO_ARTIST))) continue; // these follow their tracks
            u32 id = so_visible(l, e->kind, e->id);
            bool unnamed = id && nameless && e->kind == SOTTO_TRACK && track(l, id)->flags & T_GONE && id < so_count(nameless, TRACKS) &&
                so_waits(nameless, id);
            // Its file is missing and other music has its name: without a snapshot not even its title may be known.
            if (e->kind == SOTTO_TRACK && (id ? !*KEY(id) : !so_waits(l, e->id))) continue;
            const char *is = !id || unnamed ? "?" : e->kind == SOTTO_TRACK ? KEY(id) : e->kind == SOTTO_ALBUM ? KEY(first_of(l, id)) : e->kind == SOTTO_ARTIST
                ? text(l, name(l, artist(l, id)->name)->text) : text(l, l->lists[id].title);
            if (n < SO_LEN(line)) { when[n] = e->when; line[n++] = (char *)(uintptr_t)is; }
        }
        if (p == L_LIKED && !(what & M_ORDER)) qsort(line, n, sizeof *line, by_text);
        say(s, "list %u %s:", p, text(l, x->title));
        for (u32 i = 0; i < n; i++) say(s, " %s", line[i]);
        for (u32 i = 0; i < n && p == L_RECENT; i++) say(s, " %u", when[i]);
        say(s, "\n");
    }
    char **line = calloc(so_count(l, TRACKS), sizeof *line);
    u32 n = 0;
    for (u32 t = 1; t < so_count(l, TRACKS); t++) if (so_there(l, t)) {
        const so_track *x = track(l, t);
        char room[400];
        snprintf(room, sizeof room, "%s %u %u %u %u %u %u", KEY(t), what & M_IDS ? t : 0, what & M_PLAYS ? x->plays : 0, what & M_PLAYS ? x->last : 0,
            what & M_DATES ? x->added : 0, what & M_HERE ? x->flags & T_HERE : 0, what & M_IDS ? so_track_album(l, t) : 0);
        line[n++] = strdup(room);
    }
    qsort(line, n, sizeof *line, by_text);
    for (u32 i = 0; i < n; i++) { say(s, "%s\n", line[i]); free(line[i]); }
    free(line);
    if (what & M_NOTES) for (u32 i = 0; i < l->note_count; i++) say(s, "note %s %s\n", text(l, l->notes[i].key), l->notes[i].value);
    if (what & M_HOME) for (u32 i = 0; i < 4; i++) say(s, "home %u %u\n", l->section[i], l->shown[i]);
    #undef KEY
}
static inline u32 *meta_of(disk *d) {
    for (u32 i = 0; i < d->sections; i++) if (d->section[i].name == 0x70u << 24) return (u32 *)(void *)d->section[i].bytes;
    return NULL;
}
static inline void rows_of_3(disk *d) { // the snapshot as format 3 had it: see "Rows of older versions" in library_save.c
    enum { WAS = 56, IS = sizeof(so_more) };
    u32 *meta = meta_of(d);
    if (!meta) return;
    meta[0] = 3;
    meta[4 + TABLES + MORE] = WAS; // so_meta.row_size
    meta[4 + 2 * TABLES + 3 + 2] = 896788464; // so_meta.layout
    for (u32 i = 0; i < d->sections; i++) if (d->section[i].name >> 24 == 0x01 + MORE) {
        disk_part *p = &d->section[i];
        u32 rows = (u32)(p->size / IS);
        for (u32 r = 0; r < rows; r++) memmove(p->bytes + (size_t)r * WAS, p->bytes + (size_t)r * IS, WAS);
        p->size = (size_t)rows * WAS;
    }
}
static inline void drop_kind(disk *d, u32 kind) { // deletes all sections of one kind
    u32 to = 0;
    for (u32 i = 0; i < d->sections; i++) if (d->section[i].name >> 24 == kind) free(d->section[i].bytes); else d->section[to++] = d->section[i];
    d->sections = to;
}
#endif
