// Sequences of operations on a library, compared after each one with a slow, simple model of it. A small disk of files
// with awkward tags is scanned, changed and scanned again, while the user likes, pins, makes playlists and undoes
// things. In between the app is closed, opened and killed. tests/test_library_random.c runs this with random input;
// with libFuzzer it searches for new paths through the code.
#include "../tests/library_store.h"

unsigned long library_steps, library_scans, library_opens, library_undos, library_refused; // statistics
#define MUST(ok, ...) do { if (!(ok)) { \
    fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok); \
    fprintf(stderr, " " __VA_ARGS__); \
    fputc('\n', stderr); \
    abort(); } } while (0)

// ---- The disk with the music ----
static const char *const folders[] = { "m", "m/A/X", "m/A/X/CD1", "m/A/X/CD2", "m/A/X (Deluxe)", "m/B", "m/B/Disc 1", "n", "n/X", "n/A/X", "n/Hits", "m/Hits",
    "m/A",
    "content://t/root%2FA%2FX", "content://t/root%2FA%20b", "m/A/Xtra", "k:\\mus" };
static const char *const roots[] = { "", "m", "n", "m/A", "m/A/X", "m/Hits", "content://t/root%2FA", "m/A/X/", "k:\\" }; // "": everything
static const char *const titles[] = { "One", "one", "One (feat. B)", "\xc3\x96ne", "", "\xff\xfe", "\xe3\x83\xa9\xe3\x83\x96", "Intro", "The One", "2", "10",
    "...", " \t", "a\nb", "Two", "Three" };
static const char *const artists[] = { "", "A", "a", "The A", "A feat. B", "A & B", "B", "\xc3\x81", "Various Artists", "<unknown>", "Unknown Artist", "C;D",
    "AC/DC", "\x1f", "C", "A, B and C" };
static const char *const albums[] = { "", "X", "x", "X (Disc 1)", "X (Disc 2)", "X CD2", "Greatest Hits", "Unknown Album", "Y", "X (Deluxe)", "!!!", "The X",
    "\xe3\x83\xa9", "Hits", "Hits [CD 1]", " " };
static const char *const genres_[] = { "", "Rock", "Jazz\x1fPop", "Slowcore; Rock", "\xff", "Death Metal", "Ambient", "???" };
typedef struct song {
    u8 folder, name, title, artist, album, by, year, disc, number, genre, mb, codec, guests, more, sound, size;
    u16 changed;
    bool there;
} song;
#define FILES 40
static song files[FILES];
static char long_text[1300];

static const char *key_of(const song *f, char out[80]) { snprintf(out, 80, "%s/%02u - s%02u.flac", folders[f->folder], f->name % 7, f->name); return out; }
// Songs from 48 on come in only four shapes, with the same length and size, like uncompressed music of equal length.
static u32 shape_of(const song *f) { return f->sound < 48 ? f->sound : 48 + f->sound % 4; }
static u32 length_of(const song *f) { return 60000 + shape_of(f) * 3000u + (f->sound & 1) * 13u; }
static so_track_in track_of(const song *f, char key[80], bool server) {
    static const char *const releases[] = { "", "r1", "r2", "r3" }, *const covers[] = { "", "in", "m/A/X/cover.jpg", "m/cover.png" };
    so_track_in t = track_in(key_of(f, key), f->title == 255 ? long_text : titles[f->title % SO_LEN(titles)], artists[f->artist % SO_LEN(artists)],
        albums[f->album % SO_LEN(albums)]);
    t.album_artist = so_str_of(artists[f->by % SO_LEN(artists)]);
    t.artists = so_str_of(f->guests == 1 ? "A\x1f" "B" : f->guests == 2 ? "\xc3\x81\x1f" "a feat. C\x1f\x1f" "D" : "");
    t.genre = so_str_of(genres_[f->genre % SO_LEN(genres_)]);
    t.year = f->year % 8 ? 1960 + f->year % 8 * 9u : 0;
    t.disc = f->disc >= 0xc0 ? f->disc * 50u : f->disc % 4;
    t.number = f->number % 12;
    t.mb_album = so_str_of(releases[f->mb & 3]);
    t.compilation = f->mb & 4;
    t.cover = so_str_of(covers[f->mb >> 3 & 3]);
    t.sort_title = so_str_of(f->mb & 32 ? "Zzz" : "");
    t.sort_artist = so_str_of(f->mb & 64 ? "Mmm" : "");
    t.format.codec = f->codec & 1 ? SOTTO_CODEC_MP3 : SOTTO_CODEC_FLAC;
    t.length_ms = length_of(f);
    t.size = 1000000u + shape_of(f) * 977u + f->size;
    if (f->mb & 128) { static char id[8]; snprintf(id, sizeof id, "t%u", f->sound); t.mb_track = so_str_of(id); }
    // No scan can tell two files with the same name, size and date apart.
    t.modified = 1000 + f->changed * 256 + f->sound;
    t.added = 1700000000 + f->sound * 40000;
    t.lyrics = so_str_of(f->more & 1 ? "[00:01.00]la la\n[00:02.00]rain" : "");
    t.track_gain = f->more & 2 ? -6.5f : NAN;
    t.here = !(f->more & 4);
    if (server) {
        static char album_key[16], artist_key[16];
        snprintf(album_key, sizeof album_key, "al%u", f->album % 16);
        // Different spellings of one name.
        snprintf(artist_key, sizeof artist_key, "ar%u", f->artist % 16 == 2 || f->artist % 16 == 3 || f->artist % 16 == 7 ? 1u : f->artist % 16u);
        t.album_key = so_str_of(f->album % SO_LEN(albums) ? album_key : "");
        t.artist_key = so_str_of(f->artist % SO_LEN(artists) ? artist_key : "");
        t.modified = 0;
        t.compilation = false; // a server gives the same value for every track of an album
        t.album_artist = so_str_of(artists[f->album * 7 % SO_LEN(artists)]);
        if (f->more & 8) { t.liked = f->more >> 4 & 1; t.plays = f->more >> 5; }
    }
    return t;
}
static bool under(const char *path, const char *root) {
    size_t n = strlen(root);
    while (n && (root[n - 1] == '/' || root[n - 1] == '\\')) n--;
    return !strncmp(path, root, n) && (!path[n] || path[n] == '/' || path[n] == '\\' || !strncmp(path + n, "%2F", 3) || !n);
}

// ---- What the user changed, as it should be ----
#define ROWS 1400
#define LISTS 40
#define ENTRIES 900
typedef struct entry { u32 id, born, dead; u8 kind; } entry;       // marks are never cleaned up here
typedef struct list { entry x[ENTRIES]; u32 n; bool exists, deleted; u32 title; } list;
// said: a hash of everything that the file or the server says about it
typedef struct row { bool liked, live, known, here; u32 plays, said, timed; song f; char key[80]; } row;
typedef struct change { u32 number, type, list, title; bool done; } change;
// unsure: there was too much for these tables
typedef struct model { row r[ROWS]; list l[LISTS]; change c[64]; u32 changes, rows, lists, notes; bool unsure; } model;
static model now;
static so_library *l;
static disk d;
static bool server, talk; // talk: prints what a single input does, TALK=1

// Albums and artists have to be looked up in the library; the rest is known here.
static u32 visible(u32 kind, u32 id) {
    if (kind == SOTTO_TRACK) return id;
    if (kind == SOTTO_PLAYLIST) return (id == L_LIKED || id >= L_FIRST) && id < now.lists && now.l[id].exists && !now.l[id].deleted ? id : 0;
    if (kind == SOTTO_ALBUM) { sotto_album a; so_library_albums(l, &id, 1, &a); return a.id; }
    if (kind == SOTTO_ARTIST) { sotto_artist a; so_library_artists(l, &id, 1, &a); return a.id; }
    return 0;
}
static u32 live_count(const list *x) { u32 n = 0; for (u32 i = 0; i < x->n; i++) n += !x->x[i].dead; return n; }
static u32 slot_at(const list *x, u32 live) { for (u32 i = 0; i < x->n; i++) if (!x->x[i].dead && !live--) return i; return x->n; }
static u32 find(const list *x, u32 kind, u32 id) {
    for (u32 i = 0; i < x->n; i++) if (!x->x[i].dead && x->x[i].kind == kind && (x->x[i].id == id || visible(kind, x->x[i].id) == id)) return i;
    return UINT32_MAX;
}
static void insert(list *x, u32 at, entry e) {
    if (x->n == ENTRIES) { now.unsure = true; return; }
    memmove(x->x + at + 1, x->x + at, (x->n++ - at) * sizeof e);
    x->x[at] = e;
}
static void take(list *x, u32 at) { memmove(x->x + at, x->x + at + 1, (--x->n - at) * sizeof x->x[0]); }
static void note(u32 number, u32 type, u32 list_, u32 title) { now.c[number % 64] = (change){ number, type, list_, title, false }; now.changes = number; }
static void sync_hearts(void) {
    for (u32 i = 1; i < now.rows; i++) now.r[i].liked = false;
    for (u32 i = 0; i < now.l[L_LIKED].n; i++) if (!now.l[L_LIKED].x[i].dead) now.r[now.l[L_LIKED].x[i].id].liked = true;
}

static bool model_undo(u32 number) {
    change *c = &now.c[number % 64];
    if (!number || c->number != number || c->done || number + SO_CHANGES <= now.changes) return false;
    list *x = &now.l[c->list];
    if (c->type == C_TITLE) {
        change *later = NULL;
        for (u32 n = number + 1; n <= now.changes && !later; n++) if (now.c[n % 64].type == C_TITLE && now.c[n % 64].list == c->list && !now.c[n % 64].done)
            later = &now.c[n % 64];
        if (later) later->title = c->title; else x->title = c->title;
    } else if (c->type == C_DELETE) x->deleted = false;
    else {
        if (x->deleted) { // gone for good once its deletion can no longer be undone
            bool can = false;
            for (u32 n = number; n <= now.changes; n++)
                can |= now.c[n % 64].type == C_DELETE && now.c[n % 64].list == c->list && !now.c[n % 64].done && n + SO_CHANGES > now.changes;
            if (!can) return false;
        }
        u32 killer = 0, pins = 0;
        if (c->list == L_PINS) {
            for (u32 i = 0; i < x->n; i++) {
                const entry *e = &x->x[i];
                if (e->born == number || (e->dead && (e->dead != number || c->type != C_ENTRIES))) continue;
                u32 v = visible(e->kind, e->id);
                bool again = !v;
                for (u32 k = 0; k < i; k++) if (x->x[k].born != number && (!x->x[k].dead || (x->x[k].dead == number && c->type == C_ENTRIES)))
                    again |= x->x[k].kind == e->kind && visible(e->kind, x->x[k].id) == v;
                pins += !again;
            }
            if (pins > SOTTO_MOST_PINS) return false;
        }
        for (bool more = c->type != C_MOVE; more;) { // what it added and a later change moved is removed with it
            more = false;
            for (u32 i = 0; i < x->n; i++) {
                u32 by = x->x[i].dead;
                if (x->x[i].born != number || !by || now.c[by % 64].number != by || now.c[by % 64].type != C_MOVE) continue;
                for (u32 k = 0; k < x->n; k++)
                    if (x->x[k].born == by && x->x[k].kind == x->x[i].kind && x->x[k].id == x->x[i].id) {
                        x->x[k].born = number;
                        more = true;
                    }
            }
        }
        for (u32 i = 0; i < x->n;) if (x->x[i].born == number) { if (x->x[i].dead) killer = x->x[i].dead; take(x, i); } else i++;
        for (u32 i = 0; i < x->n; i++) if (x->x[i].dead == number) {
            if (c->type == C_MOVE && killer) { x->x[i].dead = killer; continue; }
            if (c->list < L_FIRST) {
                u32 v = visible(x->x[i].kind, x->x[i].id), again = find(x, x->x[i].kind, v ? v : x->x[i].id);
                if (again != UINT32_MAX) { take(x, again); i -= again < i; }
            }
            x->x[i].dead = 0;
        }
        sync_hearts();
    }
    c->done = true;
    return true;
}

// ---- Reading the library ----
static u32 row_with(so_library *l_, so_str key) { so_settle(l_); return so_track_with_key(l_, key); }
static u32 row_of(const char *key) { return row_with(l, so_str_of(key)); }
static u64 mix(u64 h, const void *bytes, size_t size) { return so_hash(bytes, size, h); }
static u64 mix_text(u64 h, const char *s) { return so_hash(s, strlen(s), h); }
static u64 mix_list(u64 h, sotto_list *x) {
    MUST(x);
    h = mix(h, &x->count, 4);
    if (x->count) h = mix(h, x->ids, x->count * 4);
    if (x->kinds) h = mix(h, x->kinds, x->count);
    for (u32 i = 0; i < x->count; i++) {
        u32 kind = x->kinds ? x->kinds[i] : x->kind, id = x->ids[i];
        if (kind == SOTTO_TRACK) {
            sotto_track t;
            MUST(so_library_tracks(l, &id, 1, &t) == 1 && t.id == id);
            u32 v[] = { t.album, t.artist, t.cover, t.length, t.disc, t.number, t.year, t.plays, (u32)t.liked, (u32)t.here, (u32)t.gone, t.format.codec };
            h = mix_text(mix_text(mix_text(mix(h, v, sizeof v), t.title), t.artist_name), t.album_title);
        } else if (kind == SOTTO_ALBUM) {
            sotto_album a;
            MUST(so_library_albums(l, &id, 1, &a) == 1 && a.id == id && a.tracks);
            u32 v[] = { a.artist, a.cover, a.year, a.tracks, a.discs, (u32)a.length, (u32)a.added, (u32)a.liked, (u32)a.here };
            h = mix_text(mix_text(mix_text(mix(h, v, sizeof v), a.title), a.artist_name), a.genre);
        } else if (kind == SOTTO_ARTIST) {
            sotto_artist a;
            MUST(so_library_artists(l, &id, 1, &a) == 1 && a.id == id);
            h = mix_text(mix_text(mix(h, (u32[]){ a.cover, a.albums, a.tracks }, 12), a.name), a.genres);
        } else if (kind == SOTTO_PLAYLIST) {
            sotto_playlist p;
            MUST(so_library_playlists(l, &id, 1, &p) == 1 && p.id == id);
            h = mix(mix_text(mix(h, (u32[]){ p.tracks, (u32)p.length, p.covers, (u32)p.can_edit }, 16), p.title), p.cover, p.covers * 4);
        }
    }
    if (talk) {
        fprintf(stderr, " %u:", x->kind);
        for (u32 i = 0; i < x->count && i < 12; i++) fprintf(stderr, "%s%u", i ? "," : "", x->ids[i]);
        fprintf(stderr, "=%04x", (u32)h & 0xffff);
    }
    so_free(x);
    return h;
}
#define LIST(what, of, id, sort, filter) so_library_list(l, what, of, id, sort, filter, "")
static u64 all_there_is(void) { // everything that can be seen
    u64 h = 1;
    for (u32 what = SOTTO_TRACK; what <= SOTTO_PLAYLIST; what++) for (u32 sort = SOTTO_SORT_OWN; sort <= SOTTO_SORT_COUNT; sort++)
        h = mix_list(h, LIST(what, SOTTO_EVERYTHING, 0, sort, 0));
    h = mix_list(h, LIST(SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_HERE));
    h = mix_list(mix_list(h, so_library_pins(l)), so_library_recent(l, 0));
    h = mix_list(h, so_library_recent_searches(l));
    for (u32 kind = SOTTO_GENRE; kind <= SOTTO_DECADE; kind++) {
        sotto_list *x = LIST(kind, SOTTO_EVERYTHING, 0, 0, 0);
        sotto_tile t[32];
        MUST(x && x->count <= 32 && so_library_tiles(l, kind, x->ids, x->count, t) == x->count);
        for (u32 i = 0; i < x->count; i++) {
            h = mix(mix_text(h, t[i].name), (u32[]){ t[i].id, t[i].albums, t[i].cover }, 12);
            sotto_list *a = LIST(SOTTO_ALBUM, kind, t[i].id, 0, 0);
            MUST(a && a->count == t[i].albums);
            h = mix_list(h, a);
        }
        so_free(x);
    }
    sotto_list *a = LIST(SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0);
    for (u32 i = 0; i < a->count; i++) h = mix_list(mix_list(h, LIST(SOTTO_ALBUM, SOTTO_ARTIST, a->ids[i], 0, 0)),
        LIST(SOTTO_TRACK, SOTTO_ARTIST, a->ids[i], 0, 0));
    so_free(a);
    for (u32 p = L_FIRST; p < now.lists; p++) h = mix_list(h, LIST(SOTTO_TRACK, SOTTO_PLAYLIST, p, 0, 0));
    if (talk) fputc('\n', stderr);
    return mix_text(h, so_library_note(l, "k"));
}
// Which tracks are together, and what the albums and artists are called. This must not depend on how the library came
// to these files.
static u64 grouping(void) {
    u64 sum = 0;
    sotto_list *a = LIST(SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0), *r = LIST(SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0);
    for (u32 i = 0; i < a->count; i++) {
        sotto_album b;
        so_library_albums(l, &a->ids[i], 1, &b);
        u64 h = mix_text(mix_text(mix(7, (u32[]){ b.year, b.tracks, b.discs }, 12), b.title), b.artist_name);
        h = mix_text(mix_text(h, b.genre), b.cover ? so_library_key(l, SOTTO_TRACK, b.cover) : "");
        sotto_list *t = LIST(SOTTO_TRACK, SOTTO_ALBUM, a->ids[i], 0, 0);
        for (u32 k = 0; k < t->count; k++) h = mix_text(h, so_library_key(l, SOTTO_TRACK, t->ids[k]));
        so_free(t);
        sum += h;
    }
    for (u32 i = 0; i < r->count; i++) {
        sotto_artist b;
        so_library_artists(l, &r->ids[i], 1, &b);
        sum += mix_text(mix(9, (u32[]){ b.albums, b.tracks }, 8), b.name);
    }
    so_free(a);
    so_free(r);
    return sum;
}
static void print_grouping(void) {
    sotto_list *a = LIST(SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0), *r = LIST(SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0);
    for (u32 i = 0; i < a->count; i++) {
        sotto_album b;
        so_library_albums(l, &a->ids[i], 1, &b);
        fprintf(stderr, "  %u \"%s\" [%s] %u x%u d%u %s cover %s\n", b.id, b.title, b.artist_name, b.year, b.tracks, b.discs, b.genre,
            so_library_key(l, SOTTO_TRACK, b.cover));
        sotto_list *t = LIST(SOTTO_TRACK, SOTTO_ALBUM, a->ids[i], 0, 0);
        for (u32 k = 0; k < t->count; k++) {
            sotto_track x;
            so_library_tracks(l, &t->ids[k], 1, &x);
            fprintf(stderr, "    %u %s: \"%.20s\" by \"%s\" (album artist \"%s\") %u.%u %u codec %u\n", x.id, so_library_key(l, SOTTO_TRACK, x.id), x.title,
                x.artist_name,
                text(l, part(l, track(l, x.id)->part)->artist), x.disc, x.number, x.year, x.format.codec);
        }
        so_free(t);
    }
    for (u32 i = 0; i < r->count; i++) {
        sotto_artist b;
        so_library_artists(l, &r->ids[i], 1, &b);
        fprintf(stderr, "  artist %u \"%s\" %u albums %u tracks\n", b.id, b.name, b.albums, b.tracks);
    }
    so_free(a);
    so_free(r);
}

static int by_key(const char *a, const char *b) { // titles as a list sorts them
    u8 x[4096], y[4096];
    u32 n = so_text_sort_key(so_str_of(a), true, x, sizeof x), m = so_text_sort_key(so_str_of(b), true, y, sizeof y), least = SO_MIN(SO_MIN(n, m), 512u);
    int c = memcmp(x, y, least);
    return c ? c : least == 512 ? 0 : (n > m) - (n < m);
}

static void check(void) {
    static u8 seen[ROWS];
    if (now.unsure) return;
    MUST(!l->broken);
    // Tracks: each one once, with the right likes and plays, and in a valid order for every sorting.
    for (u32 sort = SOTTO_SORT_ADDED; sort <= SOTTO_SORT_YEAR; sort++) {
        sotto_list *t = LIST(SOTTO_TRACK, SOTTO_EVERYTHING, 0, sort, 0);
        sotto_track x, before = { 0 };
        u32 live = 0;
        memset(seen, 0, sizeof seen);
        for (u32 i = 1; i < now.rows; i++) live += now.r[i].live;
        MUST(t && t->count == live, "%u tracks, should be %u", t ? t->count : 0, live);
        for (u32 i = 0; i < t->count; i++, before = x) {
            u32 id = t->ids[i];
            MUST(id < now.rows && !seen[id]++ && now.r[id].live);
            so_library_tracks(l, &id, 1, &x);
            // Albums stay together, and each track has the date of its album; tracks without an album have their own.
            if (sort == SOTTO_SORT_ADDED) {
                static u32 when;
                static u8 begun_[ROWS];
                u32 old_ = x.album ? album(l, x.album)->added : track(l, id)->added;
                if (!i) memset(begun_, 0, sizeof begun_);
                MUST(!i || old_ <= when, "%u is older than what stands before it", id);
                MUST(old_ <= track(l, id)->added || server, "%u is older than its album", id);
                if (x.album && (!i || before.album != x.album)) MUST(x.album < ROWS && !begun_[x.album]++, "album %u is torn apart", x.album);
                when = old_;
            }
            if (i && sort == SOTTO_SORT_NAME) MUST(by_key(more(l, before.id)->sort_title ? "Zzz" : before.title, more(l, id)->sort_title ? "Zzz"
                : x.title) <= 0, "\"%s\" before \"%s\"", before.title, x.title);
            if (sort != SOTTO_SORT_ADDED) continue;
            MUST(!strcmp(so_library_key(l, SOTTO_TRACK, id), now.r[id].key), "%u: %s, should be %s", id, so_library_key(l, SOTTO_TRACK, id), now.r[id].key);
        }
        so_free(t);
    }
    for (u32 i = 1; i < now.rows; i++) if (now.r[i].known) {
        sotto_track x;
        so_library_tracks(l, &i, 1, &x);
        MUST(x.id == i && x.title[0] && !x.gone == now.r[i].live && !x.liked == !now.r[i].liked && x.plays == now.r[i].plays,
            "%u: gone %d liked %d plays %u, should be live %d liked %d plays %u", i, x.gone, x.liked, x.plays, now.r[i].live, now.r[i].liked, now.r[i].plays);
        MUST(!now.r[i].live || x.length == (now.r[i].timed ? now.r[i].timed : length_of(&now.r[i].f)),
            "%u: length %u, should be %u", i, x.length, now.r[i].timed);
        MUST(!x.here == !(now.r[i].here && now.r[i].live), "%u: here %d, should be %d", i, x.here, now.r[i].here);
    }
    // Albums: every track is in one, or in none.
    sotto_list *a = LIST(SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0);
    memset(seen, 0, sizeof seen);
    for (u32 i = 0; i < a->count; i++) {
        sotto_album b;
        so_library_albums(l, &a->ids[i], 1, &b);
        sotto_list *t = LIST(SOTTO_TRACK, SOTTO_ALBUM, a->ids[i], 0, 0);
        u64 length = 0;
        MUST(t->count == b.tracks && b.tracks && (b.title[0] || server));
        for (u32 k = 0; k < t->count; k++) {
            sotto_track x;
            so_library_tracks(l, &t->ids[k], 1, &x);
            MUST(x.album == a->ids[i] && !seen[x.id]++ && !strcmp(x.album_title, b.title));
            length += x.length;
        }
        MUST(length == b.length);
        so_free(t);
    }
    if (!server) for (u32 i = 1; i < now.rows; i++) if (now.r[i].live) {
        const char *title = albums[now.r[i].f.album % SO_LEN(albums)];
        MUST(seen[i] == (title[0] && strcmp(title, "Unknown Album") && strcmp(title, " ")), "%u in \"%s\"", i, title);
    }
    so_free(a);
    // Lists.
    for (u32 p = 0; p < now.lists; p++) {
        const list *x = &now.l[p];
        if (p == L_SAVED || (p >= L_FIRST && (!x->exists || x->deleted))) continue;
        sotto_list *is = p == L_PINS ? so_library_pins(l) : p == L_SEARCHES ? so_library_recent_searches(l) : p == L_RECENT
            ? so_list_entries(l, L_RECENT, true, 200) : LIST(SOTTO_TRACK, SOTTO_PLAYLIST, p, 0, 0);
        u32 n = 0;
        for (u32 i = 0; i < x->n; i++) {
            const entry *e = &x->x[p == L_PINS || p >= L_FIRST ? i : x->n - 1 - i];
            u32 v = e->dead ? 0 : visible(e->kind, e->id), k = 0;
            if (p < L_FIRST && p != L_LIKED) while (k < n && !(is->ids[k] == v && is->kinds[k] == e->kind)) k++; else k = n;
            if (!v || k < n) continue;
            // Files that came back brought one more. It waits until there is room.
            if (p == L_PINS && n == SOTTO_MOST_PINS) break;
            MUST(n < is->count && is->ids[n] == v && (!is->kinds || is->kinds[n] == e->kind), "list %u at %u", p, n);
            n++;
        }
        MUST(n == is->count, "list %u: %u, should be %u", p, is->count, n);
        so_free(is);
        if (p < L_FIRST) continue;
        sotto_playlist q;
        MUST(so_library_playlists(l, &p, 1, &q) == 1 && q.tracks == n && strtoul(q.title, NULL, 10) == x->title, "playlist %u \"%s\", should be %u", p,
            q.title, x->title);
    }
}

// ---- Scanning ----
static song scanned[FILES];                    // the disk as the scan finds it
static so_import *scan; static u32 scan_at, scan_root, scan_spare; static bool scan_whole;
static bool in_scan(const song *f) { char k[80]; key_of(f, k); return f->there && under(k, roots[scan_root]) && !(scan_spare && under(k, roots[scan_spare])); }
static model begun; // the model when the scan began
static u32 record[ROWS]; // what each row was made of at that time
// How often a file had the name, size and date of an earlier one. Nobody can tell such files apart, so the old tags
// stay.
unsigned long library_same_dates;
static bool same_date(const song *a, const song *b) { // of two files with the same name
    char key[80];
    so_track_in x = track_of(a, key, server), y = track_of(b, key, server);
    return !server && x.size == y.size && x.modified == y.modified;
}
// A hash of everything that the file or the server says about it, as the library reads it: "" and " \t" count as the
// same.
static u32 said_of(const song *f) {
    static char clean[4][8192];
    char key[80];
    so_track_in t = track_of(f, key, server);
    so_str *one[] = { &t.title, &t.artist, &t.album, &t.album_artist };
    for (u32 i = 0; i < SO_LEN(one); i++) *one[i] = (so_str){ clean[i], so_text_clean(*one[i], clean[i], sizeof clean[i]) };
    if (!t.title.size && !t.number) t.number = f->name % 7; // taken from the file name
    so_record(l, 0);
    so_encode(l, &t);
    return so_hash_of((so_str){ (const char *)l->record, l->record_size });
}
// Updates a row after its file was seen. false: the library has not taken it over yet.
static bool learn(u32 id, const song *f) {
    char key[80];
    row *r = &now.r[id];
    if (id >= ROWS) { now.unsure = true; return true; }
    so_track_in t = track_of(f, key, server);
    u32 said = said_of(f);
    if (id < begun.rows && begun.r[id].known && begun.r[id].said != said && more(l, id)->record == record[id]) {
        if (strcmp(begun.r[id].key, key) || !same_date(f, &begun.r[id].f)) return false;
        library_same_dates++;
        r->live = true;
        return true;
    }
    for (u32 i = now.rows; i <= id; i++) now.r[i] = (row){ 0 };
    now.rows = SO_MAX(now.rows, id + 1);
    // Files that changed places.
    for (u32 i = 1; i < now.rows; i++) if (i != id && now.r[i].known && !strcmp(now.r[i].key, key)) { now.r[i].live = false; now.r[i].key[0] = 0; }
    // A row without its name came back as a file that was found again.
    bool same = r->known && r->said == said && !strcmp(r->key, key);
    if (length_of(&r->f) != length_of(f) || ((r->f.codec ^ f->codec) & 1)) r->timed = 0;
    r->said = said;
    memcpy(r->key, key, 80);
    r->f = *f;
    if (!same) r->here |= t.here;
    if (t.plays >= 0 && !same) r->plays = (u32)t.plays;
    r->live = r->known = true;
    return true;
}

// Which row does a file belong to? The rules at the top of library_import.c, written once more in the slowest and
// plainest way: every file against every row.
typedef struct face { char title[8192], artist[8192], album[200]; u32 titles, artists, number; u64 size; so_str id; char id_[8]; } face;
static void face_of(const song *f, face *x) {
    static char clean[8192], artist_[1000], by[1000];
    char key[80];
    bool given;
    so_track_in t = track_of(f, key, server);
    t.artist = (so_str){ artist_, so_text_clean(t.artist, artist_, sizeof artist_) };
    t.album_artist = (so_str){ by, so_text_clean(t.album_artist, by, sizeof by) };
    so_str title = { clean, so_text_clean(t.title, clean, 1000) };
    if (!title.size) { // taken from the file name
        title.size = (u32)snprintf(clean, sizeof clean, "s%02u", f->name);
        if (!t.number) t.number = f->name % 7;
    }
    x->titles = so_text_fold(title, x->title, sizeof x->title, NULL);
    x->artists = so_text_fold(so_main_artist(&t, &given), x->artist, sizeof x->artist, NULL);
    if (x->artists > 4 && !memcmp(x->artist, "the ", 4)) memmove(x->artist, x->artist + 4, x->artists -= 4);
    x->album[so_text_clean(t.album, x->album, sizeof x->album - 1)] = 0;
    so_str album_ = so_str_of(x->album);
    so_disc_of(&album_);
    x->album[album_.size] = 0;
    if (!strcmp(x->album, "Unknown Album")) x->album[0] = 0;
    x->number = t.number;
    x->size = t.size;
    if (t.mb_track.size) memcpy(x->id_, t.mb_track.at, t.mb_track.size);
    x->id = (so_str){ x->id_, t.mb_track.size };
}
static bool same_tags(const face *a, const face *b) {
    return a->titles == b->titles && a->artists == b->artists && !memcmp(a->title, b->title, a->titles) && !memcmp(a->artist, b->artist, a->artists);
}
static bool same_id(const face *a, const face *b) { return a->id.size && so_str_same(a->id, b->id); }
static u32 fits(const song *f, const row *r) { // 1 to 5, or 0 when it does not fit
    static face a, b;
    face_of(f, &a);
    face_of(&r->f, &b);
    bool both = a.artists && b.artists, tags = same_tags(&a, &b), id = same_id(&a, &b);
    u32 m = length_of(f), n = length_of(&r->f);
    if (m != n || ((f->codec ^ r->f.codec) & 1)) return both && tags && a.number && a.number == b.number && *a.album && !strcmp(a.album, b.album)
        && (m > n ? m - n : n - m) <= 2000 ? 4 : 0;
    if (a.size == b.size && ((both && tags) || id)) return 1;
    if (a.size == b.size && !both && (tags || !(f->codec & 1) || f->name == r->f.name)) return 2;
    if (id || !both || !tags) return id ? 3 : 0;
    return a.number == b.number && !strcmp(a.album, b.album) ? 3 : length_of(f) % 1000 ? 5 : 0;
}
#define LEFT_OUT UINT32_MAX
static u32 who[FILES]; // the row of each scanned file, 0: a new one
static bool copied[ROWS]; // was missing already, and its music arrived as a new row
static void who_is_it(bool ok) {
    enum { MISSING = 1, UNSEEN = 2, BLOCKED = 4 };
    static u8 state[ROWS];
    static u32 place[FILES], fit_[FILES][ROWS];
    static bool open[FILES], keep[FILES], unsure[FILES];
    static face a, b;
    char key[80];
    memset(copied, 0, sizeof copied);
    memset(unsure, 0, sizeof unsure);
    for (u32 r = 1; r < begun.rows; r++) {
        const row *x = &begun.r[r];
        bool looked = server || (under(x->key, roots[scan_root]) && !(scan_spare && under(x->key, roots[scan_spare])));
        state[r] = (u8)(x->known ? UNSEEN | (!x->live || (looked && ok && scan_whole) ? MISSING : 0) : 0);
    }
    for (u32 i = 0; i < scan_at; i++) {
        const song *f = &scanned[i];
        who[i] = place[i] = 0;
        if (!(open[i] = in_scan(f))) continue;
        key_of(f, key);
        for (u32 r = 1; r < begun.rows; r++) if (begun.r[r].known && !strcmp(begun.r[r].key, key)) place[i] = r;
        if (!place[i]) continue;
        const row *x = &begun.r[place[i]];
        face_of(f, &a);
        face_of(&x->f, &b);
        u32 m = length_of(f), n = length_of(&x->f);
        bool same = same_tags(&a, &b) || same_id(&a, &b), near = (m > n ? m - n : n - m) <= 1000 && !((f->codec ^ x->f.codec) & 1);
        keep[i] = same || near;
        if ((same && near) || x->said == said_of(f) || same_date(f, &x->f)) {
            who[i] = place[i];
            open[i] = false;
            state[place[i]] = 0;
        }
        else state[place[i]] |= MISSING;
    }
    for (u32 i = 0; i < scan_at; i++) for (u32 r = 1; r < begun.rows && open[i]; r++) fit_[i][r] = state[r] & UNSEEN ? fits(&scanned[i], &begun.r[r]) : 0;
    for (u32 level = 1; level <= 5; level++) {
        static u32 found[FILES], files_of[ROWS];
        memset(files_of, 0, sizeof files_of);
        for (u32 i = 0; i < scan_at; i++) {
            // a file that disappeared in this scan has priority over those missing for longer
            bool now_gone = false;
            for (u32 r = 1; r < begun.rows; r++) now_gone |= state[r] & UNSEEN && fit_[i][r] == level && begun.r[r].live;
            for (u32 r = found[i] = 0; r < begun.rows; r++)
                if (r && open[i] && !unsure[i] && state[r] & UNSEEN && fit_[i][r] == level && (begun.r[r].live || !now_gone)) {
                found[i] = found[i] ? LEFT_OUT : state[r] == (UNSEEN | MISSING) ? r : LEFT_OUT;
                files_of[r]++;
            }
        }
        for (u32 i = 0; i < scan_at; i++) if (found[i] == LEFT_OUT || (found[i] && files_of[found[i]] > 1)) { // then the library does not guess
            for (u32 r = 1; r < begun.rows; r++) if (state[r] & UNSEEN && fit_[i][r] == level && !unsure[i]) {
                state[r] |= BLOCKED;
                copied[r] |= level == 1 && !begun.r[r].live;
            }
            unsure[i] = true;
        }
        // Only after all of them were checked: the order of the files must not matter.
        for (u32 i = 0; i < scan_at; i++) if (found[i] && !unsure[i]) {
            if (state[found[i]] & BLOCKED) unsure[i] = true; else { who[i] = found[i]; open[i] = false; }
        }
        for (u32 i = 0; i < scan_at; i++) if (who[i]) state[who[i]] = 0;
    }
    for (u32 i = 0; i < scan_at; i++) if (open[i]) {
        for (u32 r = 1; r < begun.rows; r++) if (r != place[i] && state[r] & UNSEEN && fit_[i][r] && !(ok && scan_whole)) who[i] = LEFT_OUT;
        if (!ok && place[i]) who[i] = LEFT_OUT;
        if (!who[i] && keep[i] && state[place[i]]) { who[i] = place[i]; state[place[i]] = 0; }
    }
}

static u32 like_path(const char *a, const char *b) {
    u32 n = (u32)strlen(a), m = (u32)strlen(b), end = 0, begin = 0;
    while (end < n && end < m && a[n - 1 - end] == b[m - 1 - end]) end++;
    while (begin < n && begin < m && a[begin] == b[begin]) begin++;
    return end * 65536 + begin;
}
static bool in_a_list(u32 id) {
    for (u32 p = 0; p < now.lists; p++) for (u32 i = 0; i < now.l[p].n; i++) {
        const entry *e = &now.l[p].x[i];
        if (e->kind == SOTTO_TRACK && e->id == id && (!e->dead || (e->dead + SO_CHANGES > now.changes && !now.c[e->dead % 64].done))) return true;
    }
    return false;
}
static void to_the_twin(u32 r) { // the file is missing, but the same one exists elsewhere: likes and plays go there
    static face a, b;
    u32 best = 0, points = 0;
    if (!now.r[r].plays && !in_a_list(r)) return;
    face_of(&now.r[r].f, &a);
    for (u32 o = 1; o < now.rows && a.artists; o++) {
        const row *x = &now.r[r], *y = &now.r[o];
        if (o == r || !y->live || length_of(&x->f) != length_of(&y->f) || ((x->f.codec ^ y->f.codec) & 1)) continue;
        face_of(&y->f, &b);
        if (a.size != b.size || !same_tags(&a, &b)) continue;
        u32 p = like_path(x->key, y->key);
        if (!best || p > points || (p == points && strcmp(y->key, now.r[best].key) < 0)) { best = o; points = p; }
    }
    if (!best) return;
    now.r[best].plays += now.r[r].plays;
    now.r[r].plays = 0;
    for (u32 p = 0; p < now.lists; p++) {
        if (p == L_LIKED && now.r[r].liked && now.r[best].liked) { u32 i = find(&now.l[p], SOTTO_TRACK, r); take(&now.l[p], i); continue; }
        for (u32 i = 0; i < now.l[p].n; i++) if (now.l[p].x[i].kind == SOTTO_TRACK && now.l[p].x[i].id == r) now.l[p].x[i].id = best;
    }
    sync_hearts();
}
// When the model cannot know the result, whatever is there counts as right, as long as it is consistent.
static void read_model(void) {
    now.rows = so_count(l, TRACKS);
    now.lists = l->list_count;
    now.unsure = now.rows > ROWS || now.lists > LISTS;
    if (now.unsure) return;
    for (u32 i = 1; i < now.rows; i++) {
        const so_track *t = track(l, i);
        row *r = &now.r[i];
        r->known = t->part;
        r->live = so_there(l, i);
        r->liked = t->flags & T_LIKED;
        r->here = t->flags & T_HERE;
        r->plays = t->plays;
        r->timed = t->flags & T_TIMED ? t->length : 0;
        snprintf(r->key, sizeof r->key, "%s", text(l, t->key));
        for (u32 k = 0; k < FILES; k++) if (scanned[k].there) { // the file it was made from, if it is one of these
            char key[80];
            so_track_in is = track_of(&scanned[k], key, server);
            if (strcmp(key, r->key)) continue;
            so_record(l, 0);
            so_encode(l, &is);
            u32 said = so_hash_of((so_str){ (const char *)l->record, l->record_size });
            if (said == more(l, i)->record) { r->f = scanned[k]; r->said = said; }
        }
    }
    for (u32 p = 0; p < now.lists; p++) {
        const so_list *x = &l->lists[p];
        list *y = &now.l[p];
        if ((now.unsure = x->count > ENTRIES)) return;
        *y = (list){ .n = x->count, .exists = x->exists, .deleted = x->deleted, .title = (u32)strtoul(text(l, x->title), NULL, 10) };
        for (u32 i = 0; i < x->count; i++) y->x[i] = (entry){ x->entry[i].id, x->entry[i].born, x->entry[i].dead, x->entry[i].kind };
    }
    now.changes = l->changes;
    memset(now.c, 0, sizeof now.c);
    for (u32 i = 0; i < SO_CHANGES; i++) if (l->change[i].type != C_NONE)
        now.c[l->change[i].number % 64] = (change){ l->change[i].number, l->change[i].type, l->change[i].list,
            (u32)strtoul(text(l, l->change[i].title), NULL, 10), false };
}

static void scan_begin(u32 root, u32 spare, bool whole) {
    if (scan) return;
    if (talk) for (u32 i = 0; i < FILES; i++) if (files[i].there) {
        const song *f = &files[i];
        char key[80];
        fprintf(stderr, "    %s: title %u artist %u album %u by %u sound %u size %u codec %u number %u disc %u year %u mb %u guests %u\n", key_of(f, key),
            f->title, f->artist, f->album, f->by, f->sound, f->size,
            f->codec, f->number, f->disc, f->year, f->mb, f->guests);
    }
    scan_root = root % SO_LEN(roots);
    scan_spare = spare % 4 == 1 ? 4 : spare % 4 == 2 ? 6 : 0;
    scan_whole = whole;
    if (server) scan_root = scan_spare = 0;
    memcpy(scanned, files, sizeof files);
    memcpy(&begun, &now, sizeof now);
    for (u32 i = 1; i < now.rows && !now.unsure; i++) record[i] = more(l, i)->record;
    scan = so_import_begin(l, whole);
    MUST(scan);
    scan_at = 0;
}
static void scan_some(u32 count) {
    for (; count && scan_at < FILES; scan_at++) {
        const song *f = &scanned[scan_at];
        char key[80];
        if (!in_scan(f)) continue;
        so_track_in t = track_of(f, key, server);
        if (server || !so_import_keep(scan, t.key, t.size, t.modified)) MUST(so_import_track(scan, &t) == SOTTO_OK);
        count--;
    }
}
static model old;
// An album whose tracks are the same as before the scan, and still belong together, keeps its id, because pins, recent
// albums and past searches refer to it. An artist who still has the same name keeps the id too. This holds whatever
// else the scan found.
static u32 was_on[ROWS], was_said[ROWS], was_many[ROWS];
static struct { u32 id; char name[200]; } was_artist[ROWS]; static u32 was_artists;
static void albums_before(void) {
    memset(was_on, 0, sizeof was_on);
    memset(was_many, 0, sizeof was_many);
    for (u32 i = 1; i < now.rows; i++) if (now.r[i].live) {
        sotto_track x;
        so_library_tracks(l, &i, 1, &x);
        was_on[i] = x.album < ROWS ? x.album : 0;
        was_said[i] = more(l, i)->record;
        was_many[was_on[i]]++;
    }
    sotto_list *r = LIST(SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0);
    for (was_artists = 0; was_artists < r->count && was_artists < ROWS; was_artists++) {
        sotto_artist b;
        so_library_artists(l, &r->ids[was_artists], 1, &b);
        was_artist[was_artists].id = b.id;
        snprintf(was_artist[was_artists].name, sizeof was_artist[0].name, "%s", b.name);
    }
    so_free(r);
}
unsigned long library_same_albums, library_same_artists, library_swapped_albums; // how many were compared, or excused
static void albums_after(void) {
    static u32 many[ROWS], is_on[ROWS];
    static bool other[ROWS]; // something is different about it
    memset(many, 0, sizeof many);
    memset(other, 0, sizeof other);
    for (u32 i = 1; i < now.rows; i++) {
        sotto_track x = { 0 };
        if (so_there(l, i)) so_library_tracks(l, &i, 1, &x);
        is_on[i] = x.album < ROWS ? x.album : 0;
        many[is_on[i]]++;
        if (was_on[i] && (!so_there(l, i) || more(l, i)->record != was_said[i] || strcmp(so_library_key(l, SOTTO_TRACK, i), old.r[i].key)))
            other[was_on[i]] = true;
    }
    for (u32 i = 1; i < now.rows; i++) {
        u32 a = was_on[i];
        if (!a || other[a] || many[is_on[i]] != was_many[a]) continue;
        bool together = is_on[i];
        for (u32 k = 1; k < now.rows && together; k++) together = (was_on[k] == a) == (is_on[k] == is_on[i]);
        if (!together) continue;
        library_same_albums++;
        // Two albums with one title: when tracks of the other album were on this one for a moment during the scan, the
        // one with more tracks has the id afterwards. This is a known limit.
        sotto_album x[2] = { 0 };
        so_library_albums(l, (sotto_id[]){ a }, 1, &x[0]);
        so_library_albums(l, (sotto_id[]){ is_on[i] }, 1, &x[1]);
        if (is_on[i] != a && x[0].title && x[1].title && !strcasecmp(x[0].title, x[1].title)) { library_swapped_albums++; continue; }
        MUST(is_on[i] == a, "album %u, on which track %u is, was %u and has the same tracks", is_on[i], i, a);
    }
    sotto_list *r = LIST(SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0);
    for (u32 i = 0; i < r->count; i++) {
        sotto_artist b;
        so_library_artists(l, &r->ids[i], 1, &b);
        for (u32 k = 0; k < was_artists; k++) if (!strcmp(was_artist[k].name, b.name) && strlen(b.name) < 190) {
            library_same_artists++;
            bool twice = false; // two with the same name, from a server
            for (u32 n = 0; n < was_artists; n++) twice |= n != k && !strcmp(was_artist[n].name, b.name);
            MUST(twice || server || was_artist[k].id == b.id, "artist \"%s\" is %u and was %u", b.name, b.id, was_artist[k].id);
        }
    }
    so_free(r);
}
static void scan_end(bool ok) {
    char key[80];
    if (!scan) return;
    if (ok) scan_some(FILES);
    if (roots[scan_root][0]) so_import_folder(scan, so_str_of(roots[scan_root])); else if (!server) for (u32 i = 0; i < SO_LEN(folders); i++)
        if (!scan_spare || !under(folders[i], roots[scan_spare])) so_import_folder(scan, so_str_of(folders[i]));
    if (scan_spare) so_import_spare(scan, so_str_of(roots[scan_spare]));
    memcpy(&old, &now, sizeof now);
    static bool mine[ROWS], mine_list[LISTS]; // the user changed it since the scan began, so the server is not followed
    for (u32 i = 1; i < now.rows && !now.unsure; i++) mine[i] = so_touched(l, 0, SOTTO_TRACK, i);
    for (u32 p = 0; p < now.lists && !now.unsure; p++) mine_list[p] = so_touched(l, 0, SOTTO_PLAYLIST, p);
    bool unsure = now.unsure;
    if (!unsure) albums_before();
    so_import_end(scan, ok, NULL);
    scan = NULL;
    library_scans++;
    if (unsure) return;
    if (so_count(l, TRACKS) <= ROWS) albums_after();
    bool hearts = false;
    for (u32 i = 0; i < scan_at; i++) if (in_scan(&scanned[i])) hearts |= server && scanned[i].more & 8;
    if (!begun.unsure) who_is_it(ok);
    for (u32 i = 0; i < scan_at; i++) {
        const song *f = &scanned[i];
        if (!in_scan(f)) continue;
        u32 id = row_of(key_of(f, key));
        MUST(id || !(ok && scan_whole), "%s was scanned", key);
        if (!begun.unsure && who[i] != LEFT_OUT && (ok || who[i])) {
            if (who[i]) MUST(id == who[i], "%s is row %u (%s), not %u", key, who[i], begun.r[who[i]].key, id);
            else MUST(id >= begun.rows, "%s is new, not row %u (%s)", key, id, begun.r[id].key);
        }
        // A file must never get the likes of another song, except where nobody can tell them apart or where the file
        // was retagged in place.
        if (id && id < begun.rows && begun.r[id].known && !begun.unsure && so_there(l, id) && begun.r[id].f.sound != f->sound && strcmp(begun.r[id].key, key)) {
            static face a, b;
            face_of(f, &a);
            face_of(&begun.r[id].f, &b);
            MUST(same_tags(&a, &b) || !a.artists || !b.artists, "%s got the row of %s", key, begun.r[id].key);
        }
        if (!id || !so_there(l, id)) continue;
        learn(id, f);
    }
    if (now.unsure) return;
    // Files that are missing: those that were expected and not found.
    for (u32 i = 1; i < now.rows; i++) if (now.r[i].live) {
        bool seen = false, looked = !server ? under(now.r[i].key, roots[scan_root]) && !(scan_spare && under(now.r[i].key, roots[scan_spare])) : true;
        for (u32 k = 0; k < scan_at && !seen; k++) seen = in_scan(&scanned[k]) && !strcmp(key_of(&scanned[k], key), now.r[i].key);
        if (!seen && looked && ok && scan_whole) now.r[i].live = false;
    }
    // It was not in the answer of the server.
    if (server && ok && scan_whole) for (u32 p = L_FIRST; p < now.lists; p++) {
        const char *k = text(l, l->lists[p].key);
        if (k[0] && k[0] != '+' && visible(SOTTO_PLAYLIST, p) && !mine_list[p]) now.l[p].deleted = true;
    }
    if (hearts) { // what a server says about likes is not followed here
        for (u32 i = 1; i < now.rows; i++) for (u32 k = 0; k < FILES; k++)
            if (now.r[i].live && scanned[k].there && scanned[k].more & 8 && !strcmp(key_of(&scanned[k], key), now.r[i].key)) {
            bool liked = track(l, i)->flags & T_LIKED;
            if (liked != now.r[i].liked && !(i < old.rows && mine[i])) MUST(liked == (scanned[k].more >> 4 & 1), "%u", i);
        }
        read_model();
    } else for (u32 i = 1; i < now.rows && !now.unsure; i++)
        // Missing now, or missing earlier with a consequence: it was copied, or another song has its place.
        if (now.r[i].known && !now.r[i].live) {
            bool moves = (i < old.rows && old.r[i].live) || (i < begun.rows && copied[i]);
            for (u32 k = 0; k < scan_at && !moves && i < begun.rows; k++) if (in_scan(&scanned[k]) && !strcmp(key_of(&scanned[k], key), begun.r[i].key)) {
                u32 is = row_of(key);
                moves = is && is != i;
            }
            if (moves) to_the_twin(i);
        }
    if (now.unsure) read_model();
}
static void compare_with_fresh(u32 seed) { // imports the same files into a new library, in another order
    if (scan || now.unsure) return;
    u64 is = grouping();
    if (talk) print_grouping();
    so_library *kept = l;
    disk other = { 0 };
    l = library_open(&other, false);
    so_import *m = so_import_begin(l, true);
    for (u32 k = 0, step = 1 + seed % (FILES - 1) / 2 * 2, i = seed % FILES; k < FILES; k++, i = (i + step) % FILES) for (u32 r = 1; r < now.rows; r++) {
        // ^a single step may miss some, so these come last
        char key[80];
        if (!now.r[r].live || r % FILES != i) continue;
        so_track_in t = track_of(&now.r[r].f, key, server);
        if (!row_of(key)) so_import_track(m, &t);
    }
    for (u32 r = 1; r < now.rows; r++) if (now.r[r].live) {
        char key[80];
        so_track_in t = track_of(&now.r[r].f, key, server);
        if (!row_of(key)) so_import_track(m, &t);
    }
    so_import_end(m, true, NULL);
    u64 fresh = grouping();
    said lists_kept = { 0 }, lists_fresh = { 0 };
    if (seed % 4 == 0) say_lists(&lists_fresh, l, false);
    if (is != fresh) { fprintf(stderr, "fresh:\n"); print_grouping(); }
    library_crash(l);
    disk_free(&other);
    l = kept;
    if (is != fresh) { fprintf(stderr, "after changes:\n"); print_grouping(); }
    MUST(is == fresh);
    if (seed % 4) return;
    say_lists(&lists_kept, l, false); // also in the same order
    const char *differs = said_differs(&lists_kept, &lists_fresh);
    MUST(!differs, "%s", differs);
    free(lists_kept.at);
    free(lists_fresh.at);
}

// ---- The app is closed, or killed ----
#define KEPT 6
// States that a journal with a missing end may lead to.
static struct { u32 records; u64 all; model m; song scanned[FILES]; } *kept; static u32 kepts;
static void forget_marks(model *m) { // changes of the last run cannot be undone
    for (u32 p = 0; p < m->lists; p++) {
        list *x = &m->l[p];
        u32 n = 0;
        for (u32 i = 0; i < x->n; i++) if (!x->x[i].dead) { x->x[n] = x->x[i]; x->x[n++].born = 0; }
        x->n = n;
    }
    memset(m->c, 0, sizeof m->c);
    m->changes = 0;
}
static void remember(void) {
    if (scan || now.unsure) return;
    u32 i = kepts++ % KEPT;
    kept[i].all = all_there_is();
    kept[i].records = d.records;
    kept[i].m = now;
    memcpy(kept[i].scanned, scanned, sizeof scanned);
}
static void open_again(void) {
    old_sections_free();
    l = library_open(&d, false);
    MUST(l);
    library_opens++;
    forget_marks(&now);
}
// A file without an artist that has the size, length and format of a missing one counts as that one, moved, once its
// own row is lost. Nobody can tell them apart.
static bool may_be_a_gone_one(const so_library *real) {
    for (u32 r = 1; r < now.rows; r++) for (u32 g = 1; now.r[r].live && g < now.rows; g++) if (now.r[g].known && !now.r[g].live) {
        char key[80];
        so_track_in x = track_of(&now.r[r].f, key, server), y = track_of(&now.r[g].f, key, server);
        bool both = name(real, track(real, r)->name)->text && name(real, track(real, g)->name)->text;
        if (x.size == y.size && x.length_ms == y.length_ms && x.format.codec == y.format.codec && !both) return true;
    }
    return false;
}
static bool in_a_playlist(const so_library *x, u32 t) {
    for (u32 p = L_FIRST; p < x->list_count; p++)
        for (u32 i = 0; i < x->lists[p].count; i++)
            if (x->lists[p].entry[i].id == t && !x->lists[p].entry[i].dead) return true;
    return false;
}
// A known limit (docs/limits.md): an import does not count as a change. When the record of a moved file is lost, the
// second copy, which has the new name, looks no newer than the store, so only names are read from it. The likes and
// plays of that track then stay on a row that waits for its old name, or has none.
static bool without_its_file(const so_library *x, const so_library *real) {
    for (u32 t = 1; t < so_count(x, TRACKS) && t < so_count(real, TRACKS); t++)
        if (!track(x, t)->key && so_there(real, t) && (track(real, t)->flags & T_LIKED || track(real, t)->plays || in_a_playlist(real, t))) return true;
    return false;
}
// The same, where the row still has its old name or was missing already. Everything else must be right: once the row
// has the new name, nothing may differ.
static bool under_its_old_name(so_library *x, const so_library *real, const said *was, u32 what) {
    static u32 kept[ROWS];
    u32 n = SO_MIN(SO_MIN(so_count(x, TRACKS), so_count(real, TRACKS)), ROWS), found = 0;
    for (u32 t = 1; t < n; t++) {
        const so_track *a = track(real, t);
        kept[t] = track(x, t)->key;
        if (so_there(x, t) || !a->key || !(a->flags & T_LIKED || a->plays || in_a_playlist(real, t)) || so_str_same(text_of(x, kept[t]), text_of(real, a->key)))
            continue;
        track_edit(x, t)->key = so_text_intern(x, text_of(real, a->key));
        found++;
    }
    said is = { 0 };
    if (found) say_made(&is, x, what);
    for (u32 t = 1; t < n; t++) if (track(x, t)->key != kept[t]) track_edit(x, t)->key = kept[t];
    bool same = found && !said_differs(was, &is);
    free(is.at);
    return same;
}
// How often the cases above and below were met and not compared.
unsigned long library_unclear, library_old_names, library_other_albums;
// Two files with the same tags, one of them missing: after damage that lost the sizes, or in a library that is built
// anew, the likes and plays of the missing one may be with the other.
static bool same_tags_as_a_gone_one(void) {
    for (u32 r = 1; r < now.rows; r++) for (u32 g = 1; now.r[r].live && g < now.rows; g++) if (now.r[g].known && !now.r[g].live) {
        const song *a = &now.r[r].f, *b = &now.r[g].f;
        if (a->title == b->title && a->artist == b->artist && a->album == b->album && a->by == b->by && a->number % 12 == b->number % 12 &&
            (a->codec ^ b->codec) % 2 == 0)
            return true;
    }
    return false;
}
// Nothing is lost in this case: without the snapshot an existing file may get the row of a missing one with the same
// music, including its plays. Only the date may be taken over when the plays had already gone to another twin, because
// the date stays on the old row. Each missing file counts once and all plays must add up, so one play too few or too
// many is noticed.
static bool went_to_a_copy(so_library *x, const so_library *real, const said *was, u32 what) {
    static struct { u32 row, plays, last; } kept[ROWS];
    static bool used[ROWS];
    memset(used, 0, sizeof used);
    u32 n = 0;
    for (u32 t = 1; t < so_count(x, TRACKS) && n < ROWS; t++) {
        const so_track *a = track(x, t);
        u32 r = so_there(x, t) ? so_track_with_key(real, text_of(x, a->key)) : 0;
        if (!r || r >= now.rows || (a->plays == track(real, r)->plays && a->last == track(real, r)->last)) continue;
        const so_track *b = track(real, r);
        char key[80];
        so_track_in o = track_of(&now.r[r].f, key, server);
        for (u32 g = 1; g < now.rows; g++) if (!used[g] && now.r[g].known && !now.r[g].live) {
            so_track_in p = track_of(&now.r[g].f, key, server);
            const so_track *c = track(real, g);
            if (o.size != p.size || o.length_ms != p.length_ms || o.format.codec != p.format.codec) continue;
            if (a->plays != b->plays + c->plays || a->last != SO_MAX(b->last, c->last)) continue;
            used[g] = true;
            kept[n].row = t; kept[n].plays = a->plays; kept[n++].last = a->last;
            break;
        }
    }
    if (!n) return false;
    for (u32 i = 0; i < n; i++) {
        const so_track *b = track(real, so_track_with_key(real, text_of(x, track(x, kept[i].row)->key)));
        so_track *a = track_edit(x, kept[i].row);
        a->plays = b->plays; a->last = b->last;
    }
    said is = { 0 };
    say_made(&is, x, what);
    for (u32 i = 0; i < n; i++) { so_track *a = track_edit(x, kept[i].row); a->plays = kept[i].plays; a->last = kept[i].last; }
    bool same = !said_differs(was, &is);
    free(is.at);
    return same;
}
// The same for a like that was given to a file that was already missing: there are as many likes as before, and each
// one is on its own track or on the same music.
static bool heart_at_a_copy(const so_library *x, const so_library *real) {
    const so_list *a = &real->lists[L_LIKED];
    bool moved_ = false;
    if (x->lists[L_LIKED].live != a->live) return false;
    for (u32 i = 0; i < a->count; i++) if (!a->entry[i].dead && a->entry[i].kind == SOTTO_TRACK) {
        u32 r = a->entry[i].id, is = so_track_with_key(x, text_of(real, track(real, r)->key));
        if (is && track(x, is)->flags & T_LIKED) continue;
        if (so_there(real, r) || r >= now.rows) return false;
        char key[80];
        bool found = false;
        so_track_in g = track_of(&now.r[r].f, key, server);
        for (u32 o = 1; o < now.rows && !found; o++) if (now.r[o].live && !(track(real, o)->flags & T_LIKED)) {
            so_track_in p = track_of(&now.r[o].f, key, server);
            u32 there = so_track_with_key(x, text_of(real, track(real, o)->key));
            found = p.size == g.size && p.length_ms == g.length_ms && p.format.codec == g.format.codec && there && track(x, there)->flags & T_LIKED;
        }
        if (!found) return false;
        moved_ = true;
    }
    return moved_;
}
// A file whose own row is lost gets the row of a missing one that fits by the rules, as if it had been moved, or as if
// a FLAC had replaced the MP3. It takes over all likes and plays of that row. When the comparison library does the
// same, nothing may differ.
static bool taken_for_a_gone_one(const so_library *x, so_library *fair, const said *is, const said *is_less, u32 what) {
    u32 n = SO_MIN(SO_MIN(so_count(x, TRACKS), so_count(fair, TRACKS)), now.rows), found = 0;
    for (u32 g = 1; g < n; g++) {
        u32 r = so_there(x, g) && !so_there(fair, g) && now.r[g].known ? so_track_with_key(fair, text_of(x, track(x, g)->key)) : 0;
        if (!r || r >= now.rows || !now.r[r].live || !fits(&now.r[r].f, &now.r[g])) continue;
        const so_track had = *track(fair, g);
        so_track *a = track_edit(fair, r);
        a->plays += had.plays;
        a->last = SO_MAX(a->last, had.last);
        a->flags |= had.flags & T_LIKED;
        u32 key = a->key;
        a = track_edit(fair, g);
        a->plays = a->last = 0;
        a->key = key;
        found++;
    }
    said was = { 0 }, was_less = { 0 };
    if (found) { say_made(&was, fair, what); say_made(&was_less, fair, what | M_NO_ALBUMS); }
    bool same = found && (!said_differs(&was, is) || !said_differs(&was_less, is_less));
    free(was.at);
    free(was_less.at);
    return same;
}
unsigned long library_to_a_copy, library_hearts_to_a_copy, library_to_one_that_fits;
// A copy whose snapshot cannot be read, and which may lack a section or some records: after the next scan everything
// the user made must be there again.
static void refused(const u8 *a) {
    if (now.unsure) return;
    library_refused++;
    disk copy = disk_copy(&d, d.records);
    so_library *real = l, *fair;
    disk whole = disk_copy(&d, d.records); // the same scan, with nothing damaged
    u32 what = M_ALL & ~M_IDS;
    if (a[2] & 1) { l = library_open(&copy, false); MUST(l && library_save(l)); library_crash(l); }
    // the scan below does not know the playlists of a server, so they are missing then
    for (u32 p = L_FIRST; p < real->list_count; p++) {
        const char *k = text(real, real->lists[p].key);
        if (k[0] && k[0] != '+') what &= ~(u32)(M_LISTS | M_PINS);
    }
    u32 *meta = meta_of(&copy), lost = 0, dropped = 0, copies = 0;
    if (meta) {
        meta[a[2] & 2 ? 0 : 3 + TABLES]++;
        u32 gone = !(a[2] & 1) ? 0 : a[2] >> 2 & 3; // what the journal builds on stays
        if (gone == 1) { drop_kind(&copy, 0x73); what &= ~(u32)M_DATES; }
        if (gone == 2) drop_kind(&copy, 0x71);
    }
    if (!meta || a[2] & 16) { // tracks are missing from the journal
        u32 to = 0;
        for (u32 i = 0; i < copy.records; i++) {
            u32 type = copy.record[i].type;
            if ((type == R_TRACK || type == R_ASSIGN) && so_mix(i / (1 + a[3] % 16), a[4]) % 3 == 0) {
                lost++; free(copy.record[i].bytes); copy.lost++; } else copy.record[to++] = copy.record[i];
        }
        copy.records = copy.grouped = copy.committed = to;
        if (copy.lost) what &= ~(u32)M_DATES;
    }
    l = library_open(&copy, false);
    MUST(l);
    if (a[2] & 32) { MUST(library_save(l)); library_crash(l); copy.lost = 0; l = library_open(&copy, false); MUST(l); }
    // With the second copy, written before the damage, nothing at all may be lost. The app always reads it.
    if (a[5] & 1) {
        u8 *bytes;
        size_t size;
        so_library_save *w = so_library_mine_begin(real);
        MUST(w && !so_library_mine_write(w, &bytes, &size));
        so_library_mine_end(real, w, false);
        MUST(!so_library_mine_restore(l, bytes, size));
        so_free(bytes);
        // Tracks may then be taken for others by their old tags. tests/test_library.c checks the albums.
        if (lost) what = (what | M_NO_ALBUMS) & ~(u32)M_PLAYS;
        dropped = lost;
        lost = 0;
        copies++;
    }
    fair = library_open(&whole, false);
    MUST(fair);
    // shows which statements of the server are new: those change a like here
    disk third = disk_copy(&d, d.records);
    so_library *probe = library_open(&third, false), *each[] = { probe, l, fair };
    MUST(probe);
    bool *is_new = calloc(now.rows + 1, sizeof *is_new);
    for (u32 i = 0; i < 3; i++) {
        so_import *m = so_import_begin(each[i], true);
        for (u32 r = 1; r < now.rows; r++) if (now.r[r].live) {
            char key[80];
            so_track_in t = track_of(&now.r[r].f, key, server);
            t.here = track(real, r)->flags & T_HERE;
            // The record that the like of the server was already known is lost, so it would count as new again. While a
            // like that was changed here waits to be sent, it is therefore passed as unknown. A really new one is
            // applied at once by the library that knows it is new, and by the other one with the next scan.
            if (what & M_NO_ALBUMS || is_new[r]) t.liked = t.plays = -1;
            so_import_track(m, &t);
        }
        so_import_end(m, true, NULL);
        for (u32 r = 1; r < now.rows && !i; r++) if (now.r[r].live) {
            u32 same = so_track_with_key(probe, text_of(real, track(real, r)->key));
            is_new[r] = same && ((track(probe, same)->flags ^ track(real, r)->flags) & T_LIKED || track(probe, same)->plays != track(real, r)->plays);
        }
    }
    free(is_new);
    library_crash(probe);
    disk_free(&third);
    MUST(!so_library_rebuilt(l));
    said was = { 0 }, is = { 0 }, was_less = { 0 }, is_less = { 0 }; // less: without the albums and artists in lists
    say_made(&is, l, what);
    say_made(&is_less, l, what | M_NO_ALBUMS);
    nameless = copies ? NULL : l;
    say_made(&was, fair, what);
    say_made(&was_less, fair, what | M_NO_ALBUMS);
    said was_rest = { 0 }, is_rest = { 0 }; // without the likes
    say_made(&was_rest, fair, what & ~(u32)M_LIKES);
    nameless = NULL;
    // With lost records a difference is allowed. tests/test_library.c checks what must still be right.
    const char *differs = lost ? NULL : said_differs(&was, &is);
    if (differs && dropped && without_its_file(l, real)) { library_old_names++; differs = NULL; }
    if (differs && dropped && under_its_old_name(l, real, &was, what)) { library_old_names++; differs = NULL; }
    if (differs && meta && (a[2] & 13) == 5 && same_tags_as_a_gone_one()) { library_unclear++; differs = NULL; }
    if (differs && may_be_a_gone_one(real)) { library_unclear++; differs = NULL; }
    if (differs && went_to_a_copy(l, real, &was, what)) { library_to_a_copy++; differs = NULL; }
    if (differs && heart_at_a_copy(l, real)) {
        say_made(&is_rest, l, what & ~(u32)M_LIKES);
        if (!said_differs(&was_rest, &is_rest)) { library_hearts_to_a_copy++; differs = NULL; }
    }
    if (differs && taken_for_a_gone_one(l, fair, &is, &is_less, what)) { library_to_one_that_fits++; differs = NULL; }
    library_crash(fair);
    disk_free(&whole);
    free(was_rest.at);
    free(is_rest.at);
    // A known limit: an album that got another row after the snapshot (album_changes_row() in tests/test_library.c).
    // Until this is solved, other faults that only concern albums or artists in lists are not noticed here either.
    if (differs && !said_differs(&was_less, &is_less)) { library_other_albums++; differs = NULL; }
    free(was_less.at);
    free(is_less.at);
    MUST(!differs, "[%s%s%s%u lost, %u gone] %s", copies ? "copy " : "", a[2] & 1 ? "saved " : "", meta ? a[2] & 2 ? "format " : "size " : "no snapshot ",
        lost, a[2] >> 2 & 3, differs);
    MUST(library_save(l));
    library_crash(l);
    so_store_report report;
    the_disk = &copy;
    MUST(!so_library_open("", false, &l, &report) && !report.snapshot_lost);
    said again = { 0 };
    say_made(&again, l, what);
    differs = said_differs(&is, &again);
    MUST(!differs, "again %s", differs);
    free(was.at);
    free(is.at);
    free(again.at);
    library_crash(l);
    disk_free(&copy);
    l = real;
    the_disk = &d;
}
static void no_two_in_one_place(const song *before) { // no disk can have that
    for (u32 i = 0; i < FILES; i++) for (u32 k = 0; k < i; k++)
        if (files[i].there && files[k].there && files[i].folder == files[k].folder && files[i].name == files[k].name) {
        memcpy(files, before, sizeof files);
        return;
    }
}
static void step(const u8 *a);
// The server only says which tracks are liked and which playlists it has. Meanwhile the user changes something here.
static void small_sync(const u8 *a) {
    static char keys[ROWS][80];
    static so_str liked[ROWS], lists[LISTS];
    static bool should[ROWS];
    u32 n = 0, k = 0, before = now.changes;
    bool ok = a[4] & 7, gone[LISTS] = { false };
    for (u32 i = 1; i < now.rows; i++) {
        should[i] = now.r[i].liked;
        if (!now.r[i].live) continue;
        bool on = so_mix(i, a[1]) & 1;
        if (ok) should[i] = on;
        memcpy(keys[n], now.r[i].key, 80);
        if (on) liked[n] = so_str_of(keys[n]), n++;
    }
    for (u32 p = L_FIRST; p < now.lists; p++) {
        const char *key = text(l, l->lists[p].key);
        if (so_mix(p, a[1]) & 2) lists[k++] = so_str_of(key); else gone[p] = ok && key[0] && key[0] != '+' && visible(SOTTO_PLAYLIST, p);
    }
    so_import *m = so_import_begin(l, false);
    MUST(m);
    so_import_likes(m, SOTTO_TRACK, liked, n);
    so_import_playlists(m, lists, k);
    if (a[2] & 1) { // the change of the user wins
        static const u8 which[] = { 21, 21, 23, 26, 27, 29, 30, 33 };
        u8 b[6] = { which[a[2] >> 1 & 7], a[3], a[4], a[5], a[1], a[2] };
        step(b);
        for (u32 i = 1; i < now.rows; i++) if (so_touched(l, 0, SOTTO_TRACK, i)) should[i] = now.r[i].liked;
        for (u32 p = L_FIRST; p < now.lists; p++) if (so_touched(l, 0, SOTTO_PLAYLIST, p)) gone[p] = false;
        if (b[0] != 33) for (u32 c = before + 1; c <= now.changes; c++) MUST(so_touched(l, 0, now.c[c % 64].list == L_LIKED ? SOTTO_TRACK
            : SOTTO_PLAYLIST, now.c[c % 64].list == L_LIKED ? now.l[L_LIKED].x[now.l[L_LIKED].n - 1].id : now.c[c % 64].list) || now.c[c % 64].list == L_LIKED);
    }
    so_import_end(m, ok, NULL);
    for (u32 i = 1; i < now.rows; i++) MUST(!(track(l, i)->flags & T_LIKED) == !should[i], "%u: liked should be %d", i, should[i]);
    for (u32 p = L_FIRST; p < now.lists; p++) {
        sotto_playlist q;
        so_library_playlists(l, &p, 1, &q);
        MUST(!q.id == (gone[p] || !visible(SOTTO_PLAYLIST, p)), "playlist %u", p);
    }
    read_model();
}
static void step(const u8 *a) { // six bytes: what to do, and with what
    if (talk) fprintf(stderr, "step %u: %u %u %u %u %u\n", a[0] % 42, a[1], a[2], a[3], a[4], a[5]);
    u32 what = a[0] % 42, n, id = 0, kind = 0;
    song *f = &files[a[1] % FILES], *g = &files[a[2] % FILES];
    library_steps++;
#define ROW(b) (now.rows > 1 ? 1 + (b) % (now.rows - 1) : 0)
#define PLAYLIST(b) (now.lists > L_FIRST ? L_FIRST + (b) % (now.lists - L_FIRST) : 0)
    switch (a[2] % 5) { // something that can be pinned, opened or added
    case 0: kind = SOTTO_TRACK; id = ROW(a[1]); break;
    case 1: kind = SOTTO_ARTIST; id = so_count(l, ARTISTS) > 1 ? 1 + a[1] % (so_count(l, ARTISTS) - 1) : 0; break;
    case 2: kind = SOTTO_PLAYLIST; id = PLAYLIST(a[1]); break;
    default: kind = SOTTO_ALBUM; id = so_count(l, ALBUMS) > 1 ? 1 + a[1] % (so_count(l, ALBUMS) - 1) : 0; break;
    }
    switch (what) {
    // The disk. A scan that is running does not see the change.
    case 0: case 1: case 2: case 3: // a new file
        if (f->there) break;
        *f = (song){ .folder = a[2] % SO_LEN(folders), .name = (u8)(f - files), .title = a[3], .artist = a[4] & 15, .album = a[5] & 15,
            .by = a[4] >> 4 & (a[5] >> 4), .number = a[1] >> 3, .year = a[5] >> 5,
            .sound = (u8)(f - files + (a[3] & 128 ? 48 : 0)), .there = true, .changed = (u16)(f->changed + 1), .guests = a[2] >> 6 };
        break;
    case 4: f->there = false; break;
    case 5: case 6: // moved or renamed
        if (f->there) {
            u8 to = a[2] % SO_LEN(folders);
            if (what == 6) f->folder = to;
            else f->name = (u8)(FILES + (a[1] % FILES) + (a[3] & 1) * FILES);
            f->changed = (u16)(f->changed + (a[3] >> 1 & 1));
        }
        break;
    case 7:
        if (a[3] & 1) { // the same file name as another file, in another folder
            bool taken = false;
            for (u32 i = 0; i < FILES; i++) taken |= files[i].there && files[i].folder == f->folder && files[i].name == g->name;
            if (!taken) f->name = g->name;
            break;
        }
        if (a[3] & 2) { // the names in a folder move up by one
            u8 last = 0;
            song *first = NULL;
            for (u32 i = 0; i < FILES; i++) if (files[i].there && files[i].folder == f->folder) {
                u8 name_ = files[i].name;
                if (first) files[i].name = last;
                else first = &files[i];
                last = name_;
            }
            if (first) first->name = last;
            break;
        }
        for (u32 i = 0; i < FILES; i++) if (files[i].folder == a[1] % SO_LEN(folders)) files[i].folder = a[2] % SO_LEN(folders); break;
    case 8: case 9: case 10: // new tags
        ((u8 *)f)[2 + a[2] % 12] = a[3];
        f->changed++;
        if (a[4] & 1) f->size++;
        break;
    // Two files change places.
    case 11: { u8 folder_ = f->folder, name_ = f->name; f->folder = g->folder; f->name = g->name; g->folder = folder_; g->name = name_; break; }
    // A copy.
    case 12: if (f->there && !g->there) { u8 name_ = (u8)(FILES * 3 + a[2] % FILES); *g = *f; g->folder = a[3] % SO_LEN(folders); g->name = name_; } break;
    // An album gets another title.
    case 13: for (u32 i = 0; i < FILES; i++) if (files[i].album == f->album) { files[i].album = a[2] & 15; files[i].changed++; } break;
    // The scan.
    case 14: case 15: case 16: scan_end(true); scan_begin(a[1] & 3 ? 0 : a[2], a[1] & 7 ? 0 : a[3], a[1] != 77); scan_end(a[1] != 78);
        compare_with_fresh(a[4]); break;
    case 17: scan_begin(a[1] & 3 ? 0 : a[2], a[3], true); break;
    case 18: if (scan) { scan_some(a[1] % 8);
        for (u32 i = 0; i < scan_at; i++) { char key[80]; u32 r;
            if (in_scan(&scanned[i]) && (r = row_of(key_of(&scanned[i], key))) && (r >= now.rows || now.r[r].known)) learn(r, &scanned[i]); } read_model();
                } break;
    case 19: if (scan) { scan_end(a[1] & 7); if (a[1] & 7) compare_with_fresh(a[2]); } break;
    case 20:
        if (scan || server) break;
        for (u32 i = 1; i < now.rows; i++) if (now.r[i].live && under(now.r[i].key, roots[1 + a[1] % (SO_LEN(roots) - 1)])) {
            now.r[i].live = false;
            old.r[i].live = true;
        }
        so_library_remove_folder(l, so_str_of(roots[1 + a[1] % (SO_LEN(roots) - 1)]));
        read_model();
        break;
    // The user.
    case 21: case 22: {
        u32 t = ROW(a[1]);
        if (!t || !now.r[t].known) break;
        bool on = a[2] & 1;
        u32 number = so_library_like(l, SOTTO_TRACK, t, on);
        MUST(!number == (now.r[t].liked == on));
        if (!number) break;
        if (on) insert(&now.l[L_LIKED], now.l[L_LIKED].n, (entry){ t, number, 0, SOTTO_TRACK });
            else now.l[L_LIKED].x[find(&now.l[L_LIKED], SOTTO_TRACK, t)].dead = number;
        now.r[t].liked = on;
        note(number, C_ENTRIES, L_LIKED, 0);
        break;
    }
    case 23: {
        char title[16];
        snprintf(title, sizeof title, "%u", a[1]);
        if (now.lists == LISTS) break;
        n = so_library_new_playlist(l, title);
        MUST(n == now.lists);
        now.l[now.lists++] = (list){ .exists = true, .title = a[1] };
        break;
    }
    case 24: case 25: {
        u32 p = PLAYLIST(a[3]);
        if (!p || !id) break;
        sotto_list *t = LIST(SOTTO_TRACK, kind, id, 0, 0);
        u32 number = so_library_playlist_add(l, p, kind, id);
        MUST(!number == (!t->count || now.l[p].deleted));
        for (u32 i = 0; number && i < t->count; i++) insert(&now.l[p], now.l[p].n, (entry){ t->ids[i], number, 0, SOTTO_TRACK });
        if (number) note(number, C_ENTRIES, p, 0);
        so_free(t);
        break;
    }
    case 26: {
        u32 p = PLAYLIST(a[1]), live = p ? live_count(&now.l[p]) : 0, at = live ? a[2] % live : 0, many = 1 + a[3] % 5;
        if (!live) break;
        u32 number = so_library_playlist_remove(l, p, at, many);
        MUST(!number == now.l[p].deleted);
        for (u32 i = slot_at(&now.l[p], at); number && i < now.l[p].n && many; i++) if (!now.l[p].x[i].dead) { now.l[p].x[i].dead = number; many--; }
        if (number) note(number, C_ENTRIES, p, 0);
        break;
    }
    case 27: case 28: { // moves inside a playlist or the pins
        u32 p = what == 28 ? L_PINS : PLAYLIST(a[1]);
        list *x = &now.l[p];
        u32 live = 0, from, to;
        if (what == 27 && !p) break;
        if (p == L_PINS) { sotto_list *s = so_library_pins(l); live = s->count; so_free(s); if (live != live_count(x)) break; } else live = live_count(x);
        if (!live) break;
        from = a[2] % live;
        to = a[3] % live;
        u32 number = p == L_PINS ? so_library_move_pin(l, from, to) : so_library_playlist_move(l, p, from, to);
        MUST(!number == (from == to || x->deleted));
        if (!number) break;
        u32 slot = slot_at(x, from);
        entry e = x->x[slot];
        x->x[slot].dead = number;
        insert(x, slot_at(x, to), (entry){ e.id, number, 0, e.kind });
        note(number, C_MOVE, p, 0);
        break;
    }
    case 29: {
        u32 p = PLAYLIST(a[1]);
        char title[16];
        snprintf(title, sizeof title, "%u", a[2]);
        if (!p) break;
        u32 number = so_library_rename_playlist(l, p, title);
        MUST(!number == (now.l[p].deleted || now.l[p].title == a[2]));
        if (number) { note(number, C_TITLE, p, now.l[p].title); now.l[p].title = a[2]; }
        break;
    }
    case 30: {
        u32 p = PLAYLIST(a[1]);
        if (!p) break;
        u32 number = so_library_delete_playlist(l, p);
        MUST(!number == now.l[p].deleted);
        if (number) { note(number, C_DELETE, p, 0); now.l[p].deleted = true; }
        break;
    }
    case 31: case 32: {
        bool on = a[3] & 3;
        u32 v = kind == SOTTO_TRACK ? 0 : visible(kind, id), at = v ? find(&now.l[L_PINS], kind, v) : UINT32_MAX;
        sotto_list *s = so_library_pins(l);
        u32 number = so_library_pin(l, kind, id, on), there = s->count;
        so_free(s);
        if (!v || (at != UINT32_MAX) == on || (on && there >= SOTTO_MOST_PINS)) { MUST(!number); break; }
        MUST(number);
        if (on) insert(&now.l[L_PINS], now.l[L_PINS].n, (entry){ v, number, 0, (u8)kind });
        else for (; at != UINT32_MAX; at = find(&now.l[L_PINS], kind, v)) now.l[L_PINS].x[at].dead = number; // two may have become one
        note(number, C_ENTRIES, L_PINS, 0);
        break;
    }
    case 33: case 34: {
        u32 number = now.changes > a[1] % 36 ? now.changes - a[1] % 36 : 0;
        bool expected = model_undo(number), is = so_library_undo(l, number);
        MUST(is == expected, "change %u of %u", number, now.changes);
        MUST(!so_library_undo(l, number) || !is);
        library_undos += is;
        break;
    }
    case 35: { u32 t = ROW(a[1]); if (t && now.r[t].known) { so_library_played(l, t, 1750000000 + a[2] * 100000, a[3] & 3); now.r[t].plays += (a[3] & 3) != 0;
        } break; }
    case 36: { // opened from Home, or found by a search
        u32 v = kind == SOTTO_TRACK && a[3] & 1 ? 0 : visible(kind, id), p = a[3] & 1 ? L_RECENT : L_SEARCHES;
        if (kind == SOTTO_TRACK && (!id || !now.r[id].known)) v = 0;
        if (p == L_RECENT) so_library_played_from(l, kind, id, 0); else so_library_remember_search(l, kind, id);
        if (!v) break;
        list *x = &now.l[p];
        u32 at = find(x, kind, v), most = p == L_RECENT ? 60 : 20;
        entry e = { v, 0, 0, (u8)kind };
        if (at != UINT32_MAX) { e = x->x[at]; e.born = 0; take(x, at); }
        insert(x, x->n, e);
        if (live_count(x) > most) take(x, slot_at(x, 0));
        break;
    }
    case 37: {
        list *x = &now.l[L_SEARCHES];
        u32 v = a[3] & 1 ? 0 : visible(kind, id), at = v ? find(x, kind, v) : UINT32_MAX, live = live_count(x);
        u32 number = a[3] & 1 ? so_library_forget_search(l, SOTTO_NOTHING, 0) : v ? so_library_forget_search(l, kind, v) : 0;
        MUST(!number == (a[3] & 1 ? !live : at == UINT32_MAX));
        for (u32 i = 0; number && i < x->n; i++) if (!x->x[i].dead && (a[3] & 1 || i == at)) x->x[i].dead = number;
        if (number) note(number, C_ENTRIES, L_SEARCHES, 0);
        break;
    }
    case 38: { // things that only have to keep working
        static const char *const words[] = { "one", "a", "x", "", "rain", "\xff", "hits b", "2" };
        for (u32 s = 0; s < SOTTO_HOME_SECTIONS; s++) { sotto_list *x = so_library_home(l, s, a[1] % 9, id); MUST(x); mix_list(0, x); }
        sotto_results *r = so_library_found_lines(so_library_search(l, words[a[2] % SO_LEN(words)], a[3] % 20));
        MUST(r);
        for (u32 i = 0; i < r->tracks.count; i++) MUST(so_there(l, r->tracks.ids[i]));
        for (u32 i = 0; i < r->albums.count; i++) MUST(visible(SOTTO_ALBUM, r->albums.ids[i]) == r->albums.ids[i]);
        for (u32 i = 0; i < r->artists.count; i++) MUST(visible(SOTTO_ARTIST, r->artists.ids[i]) == r->artists.ids[i]);
        so_free(r);
        mix_list(0, so_library_similar(l, kind, id, a[1] % 9));
        mix_list(0, so_library_most_played(l, kind == SOTTO_ARTIST ? id : 0, a[1] % 9));
        so_library_set_note(l, "k", titles[a[4] % 4]);
        so_library_set_home_order(l, (u8[]){ 1, 0, 3, 2 }, (u8[]){ 1, a[4] & 1, 1, 0 });
        so_library_gain(l, id);
        u32 t = ROW(a[1]);
        if (t && now.r[t].known) {
            if (a[3] & 1) { so_library_set_here(l, t, a[3] & 2); now.r[t].here = a[3] & 2; }
            if (a[3] & 4) so_library_set_lyrics(l, t, so_str_of(a[3] & 8 ? "" : "la\nrain"));
            if (a[3] & 16) so_library_set_gain(l, t, -3.5f, 0.5f);
            if (a[3] & 32 && now.r[t].live && track(l, t)->length != 1000 + a[4]) { so_library_set_length(l, t, 1000 + a[4]); now.r[t].timed = 1000 + a[4]; }
        }
        break;
    }
    case 39: // closed or killed
        if (scan) break;
        if ((a[1] & 3) == 0) {
            u64 before = all_there_is();
            bool full = a[1] & 4;
            if (full) MUST(library_save(l));
            if (a[1] & 8) so_library_close(l); else library_crash(l);
            d.committed = d.records;
            open_again();
            u64 after = all_there_is();
            MUST(before == after);
            kepts = 0;
        // the music of the current state, built again from tracks, parts and names
        } else if ((a[1] & 3) == 1) {
            u64 before = grouping();
            so_rebuild(l);
            u64 after = grouping();
            MUST(before == after);
        } else if ((a[1] & 0x83) == 0x82) refused(a);
        else if ((a[1] & 3) == 2 && kepts) { // an earlier state
            u32 i = a[2] % SO_MIN(kepts, KEPT);
            if (kept[i].records > d.records) break;
            disk copy = disk_copy(&d, kept[i].records);
            library_crash(l);
            disk_free(&d);
            d = copy;
            now = kept[i].m;
            memcpy(scanned, kept[i].scanned, sizeof scanned);
            open_again();
            u64 after = all_there_is();
            MUST(after == kept[i].all);
            kepts = 0;
        } else { // cut off anywhere: the result must be a valid library
            disk copy = disk_copy(&d, d.records ? (a[2] | (u32)a[3] << 8) % (d.records + 1) : 0);
            so_library *real = l;
            l = library_open(&copy, false);
            MUST(l);
            u64 before = all_there_is();
            MUST(library_save(l));
            library_crash(l);
            the_disk = &copy;
            l = library_open(&copy, false);
            u64 after = all_there_is();
            MUST(before == after);
            library_crash(l);
            disk_free(&copy);
            l = real;
            the_disk = &d;
        }
        break;
    case 40: if (!scan && server) small_sync(a); break;
    case 41: { // a server knows it now
        char key[16];
        u32 p = PLAYLIST(a[1]);
        snprintf(key, sizeof key, a[2] & 1 ? "+%u" : "p%u", p);
        if (p) so_library_playlist_key(l, p, so_str_of(key));
        break;
    }
    default: break;
    }
}

int LLVMFuzzerTestOneInput(const u8 *in, size_t size);
int LLVMFuzzerTestOneInput(const u8 *in, size_t size) {
    if (size < 7) return 0;
    if (!kept) kept = calloc(KEPT, sizeof *kept);
    memset(long_text, 'x', sizeof long_text - 1);
    memset(files, 0, sizeof files);
    memset(scanned, 0, sizeof scanned);
    memset(&now, 0, sizeof now);
    server = in[0] & 1;
    so_import_every = 1 + in[1] % 40; // an import is split into the same steps each time
    now.rows = 1;
    now.lists = L_FIRST;
    for (u32 i = 0; i < L_FIRST; i++) now.l[i].exists = true;
    kepts = 0;
    scan = NULL;
    l = library_open(&d, false);
    MUST(l);
    talk = getenv("TALK") != NULL;
    for (size_t i = 1; i + 6 <= size && i < 6 * 200 && !now.unsure; i += 6) {
        song before[FILES];
        memcpy(before, files, sizeof before);
        step(in + i);
        no_two_in_one_place(before);
        check();
        remember();
    }
    if (!scan && in[0] & 2) refused(in + 1);
    if (scan) so_import_end(scan, false, NULL);
    library_crash(l);
    disk_free(&d);
    old_sections_free();
    return 0;
}
