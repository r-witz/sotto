// Tests scan.c and files.c: first with a file system in memory that fails and changes at random, compared with a simple
// model; then with links, dates and odd names on the real one.
#include "../src/scan.h"
#include "../src/files.h"
#include "flac.h"
#include "test.h"
#include <math.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

static u64 seed = 1;
static u32 any(u32 n) { seed = seed * 6364136223846793005u + 1442695040888963407u; return (u32)((seed >> 33) % n); }

// ---- A library that only records what it is told ----
typedef struct item { char *path; char title[48], artist[48], cover[200], lyrics[48]; u32 number, length; u64 size; i64 stamp, added; bool seen; } item;
typedef struct lib {
    so_mutex lock;
    item *items;
    u32 count, room, asked, put, ends;
    char *spare[4096];
    u32 spares;
    char *folder[16];
    u32 folders;
    i32 problem;
    bool stopped, over;
    u32 again;
    char *disks;
} lib;
static bool under(const char *path, const char *folder) { size_t n = strlen(folder); return !strncmp(path, folder, n) && (!path[n] || path[n] == '/'); }
static item *find(lib *l, const char *path) { for (u32 i = 0; i < l->count; i++) if (!strcmp(l->items[i].path, path)) return &l->items[i]; return NULL; }
static void known(void *u, so_scan_file *f, u32 n) {
    lib *l = u;
    so_lock(&l->lock);
    l->asked += n;
    for (u32 i = 0; i < n; i++) { item *t = find(l, f[i].path.at); if (t && t->size == f[i].size && t->stamp == f[i].stamp) t->seen = f[i].known = true; }
    so_unlock(&l->lock);
}
static void text(char *out, size_t room, so_str s) { snprintf(out, room, "%.*s", (int)s.size, s.at); }
static void tracks(void *u, const so_track_in *t, u32 n) {
    lib *l = u;
    CHECK(n && n <= 8);
    so_lock(&l->lock);
    l->put += n;
    for (u32 i = 0; i < n; i++, t++) {
        CHECK(!t->key.at[t->key.size]);
        item *e = find(l, t->key.at);
        if (!e) {
            if (!so_reserve(&l->items, &l->room, l->count + 1)) abort();
            e = &l->items[l->count++];
            memset(e, 0, sizeof *e);
            e->path = strdup(t->key.at);
        }
        CHECK(!e->seen, "put twice: %s", e->path);
        text(e->title, sizeof e->title, t->title);
        text(e->artist, sizeof e->artist, t->artist);
        text(e->cover, sizeof e->cover, t->cover);
        text(e->lyrics, sizeof e->lyrics, t->lyrics);
        e->number = t->number; e->length = t->length_ms; e->size = t->size; e->stamp = t->modified; e->added = t->added; e->seen = true;
        CHECK(t->title.size && isnan(t->track_gain) && t->plays == -1 && t->liked == -1);
    }
    so_unlock(&l->lock);
}
static void spare(void *u, so_str p) {
    lib *l = u;
    so_lock(&l->lock);
    if (l->spares < SO_LEN(l->spare)) l->spare[l->spares++] = strdup(p.at);
    so_unlock(&l->lock);
}
static void folder(void *u, so_str p) { lib *l = u; so_lock(&l->lock); CHECK(l->folders < 16); l->folder[l->folders++] = strdup(p.at); so_unlock(&l->lock); }
static void end(void *u, i32 problem, bool stopped, u32 again) {
    lib *l = u;
    so_lock(&l->lock);
    l->ends++; l->problem = problem; l->stopped = stopped; l->again = again;
    u32 kept = 0;
    for (u32 i = 0; i < l->count; i++) {
        bool gone = false;
        for (u32 j = 0; j < l->folders; j++) gone |= under(l->items[i].path, l->folder[j]);
        for (u32 j = 0; j < l->spares; j++) if (under(l->items[i].path, l->spare[j])) gone = false;
        if (gone && !stopped && !l->items[i].seen) free(l->items[i].path); else l->items[kept++] = l->items[i];
    }
    l->count = kept;
    __atomic_store_n(&l->over, true, __ATOMIC_RELEASE);
    so_unlock(&l->lock);
}
static void lib_clear(lib *l) { for (u32 i = 0; i < l->count; i++) free(l->items[i].path); l->count = 0; so_free(l->disks); l->disks = NULL; }

static bool scan(lib *l, const sotto_files *files, const so_scan_root *roots, u32 count, bool thorough, u32 threads, u32 stop_after) {
    for (u32 i = 0; i < l->count; i++) l->items[i].seen = false;
    l->asked = l->put = l->ends = 0;
    l->over = false;
    so_scan_env env = { l, files, NULL, known, tracks, spare, folder, end, l->disks };
    so_scan *s = so_scan_new(&env, roots, count, thorough);
    if (!s) return false;
    if (threads) {
        CHECK(so_scan_start(s, threads));
        if (stop_after) { usleep(stop_after); so_scan_stop(s); }
    } else { while (so_scan_step(s)) if (stop_after && !--stop_after) so_scan_stop(s); CHECK(!so_scan_step(s)); }
    if (!threads) { u32 d, t, bad; so_scan_counts(s, &d, &t, &bad); CHECK(d <= t && bad <= d && (l->stopped || d == t)); }
    while (!__atomic_load_n(&l->over, __ATOMIC_ACQUIRE)) usleep(50);
    char *disks = so_scan_disks(s);
    if (disks) { so_free(l->disks); l->disks = disks; }
    so_scan_free(s);
    CHECK(l->ends == 1 && l->over);
    for (u32 i = 0; i < l->spares; i++) free(l->spare[i]);
    for (u32 i = 0; i < l->folders; i++) free(l->folder[i]);
    l->spares = l->folders = 0;
    return true;
}

// ---- Files in memory ----
typedef struct node { char name[40]; struct node *child, *next; bool is_folder; u32 version; i64 modified; i32 problem; bool broken, bad_read; } node;
static node disk = { .name = "", .is_folder = true };
static node *at_path(const char *path) {
    node *n = &disk;
    while (n && *path) {
        size_t k = strcspn(++path, "/");
        node *c = n->child;
        while (c && (strlen(c->name) != k || strncmp(c->name, path, k))) c = c->next;
        n = c;
        path += k;
    }
    return n;
}
static void content(const node *n, flac *f) {
    if (n->broken) { f->size = 0; flac_put(f, "nothing that anybody knows", 26); return; }
    char title[40], number[32];
    snprintf(title, sizeof title, "TITLE=T%u", n->version);
    snprintf(number, sizeof number, "TRACKNUMBER=%u", n->version % 20 + 1);
    flac_make(f, (const char *[]){ title, "ARTIST=A", number, NULL }, NULL, 0, 1);
}
static bool is_flac(const node *n) { size_t k = strlen(n->name); return !n->is_folder && k > 5 && !strcmp(n->name + k - 5, ".flac"); }
static i32 m_list(void *u, const char *path, sotto_file_add add, void *to) {
    (void)u;
    node *n = at_path(path);
    if (!n || !n->is_folder) return SOTTO_NOT_FOUND;
    u32 i = 0;
    for (node *c = n->child; c; c = c->next, i++) {
        if (n->problem && i == 2) break; // fails half way
        char p[1200];
        flac f = { 0 };
        snprintf(p, sizeof p, "%s/%s", path, c->name);
        if (is_flac(c)) content(c, &f);
        add(to, p, c->is_folder, c->is_folder ? 0 : f.size ? f.size : 10 + c->version, c->modified);
        free(f.at);
    }
    return n->problem;
}
typedef struct opened { flac f; bool bad; } opened;
static void *m_open(void *u, const char *path, u64 *size) {
    (void)u;
    node *n = at_path(path);
    if (!n || n->is_folder || n->problem) return NULL;
    opened *o = calloc(1, sizeof *o);
    if (is_flac(n)) content(n, &o->f);
    else {
        char t[40];
        flac_put(&o->f, t, (size_t)snprintf(t, sizeof t, "words of %u     ", n->version));
        o->f.size = 10 + n->version > o->f.size ? o->f.size : 10 + n->version;
    }
    o->bad = n->bad_read;
    *size = o->f.size;
    return o;
}
static i64 m_read(void *u, void *file, u64 at, void *to, size_t size) {
    (void)u;
    opened *o = file;
    if (o->bad) return SOTTO_BAD_FILE;
    if (at >= o->f.size) return 0;
    size = SO_MIN(size, o->f.size - at);
    memcpy(to, o->f.at + at, size);
    return (i64)size;
}
static void m_close(void *u, void *file) { (void)u; free(((opened *)file)->f.at); free(file); }
static const sotto_files memory = { m_list, m_open, m_read, m_close };

static node *add(node *in, const char *name, bool is_folder) {
    for (node *c = in->child; c; c = c->next) if (!strcmp(c->name, name)) return c;
    node *n = calloc(1, sizeof *n);
    snprintf(n->name, sizeof n->name, "%s", name);
    n->is_folder = is_folder; n->version = any(1000); n->modified = 1000 + any(1000000);
    n->next = in->child; in->child = n;
    return n;
}
static void drop(node *n) { while (n->child) { node *c = n->child; n->child = c->next; drop(c); free(c); } }
static node *random_folder(void) {
    node *n = &disk;
    for (u32 depth = 1 + any(5); depth--;) {
        u32 k = 0;
        for (node *c = n->child; c; c = c->next) k += c->is_folder;
        if (!k) break;
        k = any(k);
        for (node *c = n->child; c; c = c->next)
            if (c->is_folder && !k--) {
                n = c;
                break;
            }
    }
    return n;
}
static void change(void) {
    static const char *const folders[] = { "Album", "CD1", "CD 2", ".hidden", "...Dots", "Scans", "@eaDir", "B-sides", "Live", "Disc 3" };
    static const char *const files[] = { "01 one.flac", "02 two.flac", "3.flac", "._x.flac", "four.flac", "cover.jpg", "back.jpg", "folder.png", "02 two.lrc",
        "four.txt", "x.pdf", ".nomedia", "Front.JPG" };
    node *f = random_folder();
    switch (any(9)) {
    case 0: case 1: add(f, folders[any(SO_LEN(folders))], true); break;
    case 2: case 3: case 4: { u32 k = any(SO_LEN(files)); if (k == 11 && any(4)) k = 0; if (f != &disk) add(f, files[k], false); break; }
    case 5: if (f->child && f != &disk && !any(3)) { node *c = f->child; f->child = c->next; drop(c); free(c); } break;
    case 6:
        for (node *c = f->child; c; c = c->next)
            if (!c->is_folder && !any(2)) {
                c->version = any(1000);
                c->modified += 1 + any(5);
                c->broken = !any(6);
            }
        break;
    case 7:
        if (any(2)) f->problem = (i32[]){ SOTTO_OK, SOTTO_OK, SOTTO_NOT_ALLOWED, 1 /* a card that is out */ }[any(4)];
        else
            for (node *c = f->child; c; c = c->next)
                if (!c->is_folder && !any(3)) c->problem = any(2) ? SOTTO_NOT_ALLOWED : 0;
        break;
    case 8: for (node *c = f->child; c; c = c->next) if (!c->is_folder && !any(3)) c->bad_read = !any(3); break;
    }
}

// The expected result of a scan, worked out in the simplest possible way. as_before: the entry must be unchanged.
typedef struct want { char path[1200], title[48], cover[200], lyrics[48]; bool as_before, any_lyrics; } want;
static want *wants;
static u32 want_count, want_room;
static void expect_before(lib *l, const char *folder_path) {
    for (u32 i = 0; i < l->count; i++) if (under(l->items[i].path, folder_path)) {
        if (!so_reserve(&wants, &want_room, want_count + 1)) abort();
        want *w = &wants[want_count++]; memset(w, 0, sizeof *w); w->as_before = true;
        snprintf(w->path, sizeof w->path, "%s", l->items[i].path); snprintf(w->title, sizeof w->title, "%s", l->items[i].title);
    }
}
static node *child(node *n, const char *name) { for (node *c = n->child; c; c = c->next) if (!strcmp(c->name, name)) return c; return NULL; }
static void cover_of(node *n, const char *path, const char *above, char *out) {
    static const char *const order[] = { "cover.jpg", "Front.JPG", "folder.png" };
    snprintf(out, 200, "%s", above);
    for (u32 i = 0; i < 3; i++) if (child(n, order[i])) { snprintf(out, 200, "%s/%s", path, order[i]); return; }
}
static void expect(lib *l, node *n, const char *path, const char *above) {
    if (n->problem) { expect_before(l, path); return; }
    if (child(n, ".nomedia")) return;
    char cover[200];
    cover_of(n, path, above, cover);
    for (node *c = n->child; c; c = c->next) {
        char p[1200];
        snprintf(p, sizeof p, "%s/%s", path, c->name);
        if (c->is_folder) {
            char own[200] = "";
            if (!strncmp(c->name, "CD", 2) || !strncmp(c->name, "Disc", 4)) cover_of(n, path, "", own);
            if (c->name[0] != '@' && (c->name[0] != '.' || c->name[1] == '.')) expect(l, c, p, own);
        } else if (is_flac(c) && c->name[0] != '.') {
            if (c->problem || c->bad_read) {
                item *old = find(l, p); // the file is already known, so it need not be read
                if (old) expect_before(l, p);
            } else if (!c->broken) {
                if (!so_reserve(&wants, &want_room, want_count + 1)) abort();
                want *w = &wants[want_count++]; memset(w, 0, sizeof *w);
                snprintf(w->path, sizeof w->path, "%s", p); snprintf(w->title, sizeof w->title, "T%u", c->version);
                snprintf(w->cover, sizeof w->cover, "%s", cover);
                node *t = !strncmp(c->name, "02", 2) ? child(n, "02 two.lrc") : !strncmp(c->name, "four", 4) ? child(n, "four.txt") : NULL;
                w->any_lyrics = t && (t->problem || t->bad_read); // lyrics could not be read: the previous ones, or none
                if (t) snprintf(w->lyrics, sizeof w->lyrics, "words of %u     ", t->version), w->lyrics[SO_MIN(10 + t->version, sizeof w->lyrics - 1)] = 0;
            }
        }
    }
}
static void model(u32 rounds) {
    lib l = { 0 };
    so_mutex_init(&l.lock);
    static const char *const names[] = { "a", "b" };
    bool fresh[2] = { true, true };
    for (u32 i = 0; i < 2; i++) add(&disk, names[i], true);
    for (u32 round = 0; round < rounds; round++) {
        for (u32 k = any(12); k--;) change();
        for (u32 i = 0; i < 2; i++) add(&disk, names[i], true)->is_folder = true;
        so_scan_root roots[3] = { { "/a", fresh[0] }, { "/b/", fresh[1] }, { "/gone", false } };
        u32 stop = any(8) ? 0 : 1 + any(20), threads = any(3) ? 0 : 1 + any(6), root_count = 2 + !any(4);
        want_count = 0;
        bool ok[2];
        for (u32 i = 0; i < 2; i++) {
            char p[3] = { '/', names[i][0], 0 };
            node *r = at_path(p);
            ok[i] = !r->problem && (r->child || fresh[i]);
            if (ok[i]) expect(&l, r, p, ""); else expect_before(&l, p);
        }
        scan(&l, &memory, roots, root_count, !any(5), threads, stop);
        if (l.stopped) { CHECK(stop); continue; } // stopped: nothing was removed, and what was read is correct, as the next round shows
        for (u32 i = 0; i < 2; i++) fresh[i] &= !ok[i];
        CHECK(l.count == want_count, "round %u: %u, not %u", round, l.count, want_count);
        for (u32 i = 0; i < want_count; i++) {
            item *t = find(&l, wants[i].path);
            CHECK(t && !strcmp(t->title, wants[i].title), "round %u: %s is %s, not %s", round, wants[i].path, t ? t->title : "missing", wants[i].title);
            if (t && !wants[i].as_before) {
                CHECK(!strcmp(t->cover, wants[i].cover), "%s: %s, not %s", t->path, t->cover, wants[i].cover);
                CHECK(wants[i].any_lyrics || !strcmp(t->lyrics, wants[i].lyrics), "%s: '%s', not '%s'", t->path, t->lyrics, wants[i].lyrics);
            }
        }
        // Scanned again without changes: only files that failed are read.
        if (!any(4)) {
            u32 before = l.count, bad = 0;
            for (u32 i = 0; i < l.count; i++) bad += l.items[i].stamp == 0;
            scan(&l, &memory, roots, 2, false, threads, 0);
            CHECK(l.count == before && l.put <= bad, "round %u: %u read again", round, l.put);
        }
    }
    lib_clear(&l); free(l.items); free(wants); wants = NULL; want_room = 0; drop(&disk);
    so_mutex_free(&l.lock);
}

// ---- The real file system ----

static char base[600];
static const char *in(const char *name) { // the paths stay allocated: there are few
    static char p[200][700]; static int count;
    char want[700]; snprintf(want, sizeof want, "%s/%s", base, name);
    for (int i = 0; i < count; i++) if (!strcmp(p[i], want)) return p[i];
    if (count == 200) abort();
    return strcpy(p[count++], want);
}
static void put(const char *name, const void *bytes, size_t size, i64 age) {
    FILE *f = fopen(in(name), "wb"); if (!f) { perror(in(name)); exit(1); } fwrite(bytes, 1, size, f); fclose(f);
    struct utimbuf t = { (time_t)(so_date() - age), (time_t)(so_date() - age) }; utime(in(name), &t);
}
static void music(const char *name, const char *title, i64 age) {
    flac f = { 0 };
    char t[100];
    snprintf(t, sizeof t, "TITLE=%s", title);
    flac_make(&f, (const char *[]){ *title ? t : "X=", NULL }, NULL, 0, 1);
    put(name, f.at, f.size, age);
    free(f.at);
}
static void folder_new(const char *name) { CHECK(!so_folder_make(in(name))); }
static const char *title_of(lib *l, const char *name) { item *t = find(l, in(name)); return t ? t->title : "missing"; }

static void real_files(void) {
    snprintf(base, sizeof base, "%s/sotto_scan_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(base)) abort();
    lib l = { 0 };
    so_mutex_init(&l.lock);
    folder_new("music/Artist/Album/CD1"); folder_new("music/deep"); folder_new("other/Shared"); folder_new("music/.git/objects");
    music("music/Artist/Album/CD1/01 - First Song.flac", "", 5000);
    music("music/Artist/Album/CD1/99 Balloons.flac", "", 5000);
    music("music/Artist/Album/CD1/12. Twelve_things.flac", "", 5000);
    music("music/Artist/Album/CD1/under_scores.flac", "", 5000);
    music("music/Artist/Album/CD1/caf\xe9.flac", "", 5000);
    music("music/deep/now.flac", "Now", 0);
    music("other/Shared/s.flac", "Shared", 5000);
    music("music/.git/objects/x.flac", "Annexed", 5000);
    put("music/Artist/Album/cover.jpg", "\xff\xd8", 2, 50);
    put("music/Artist/Album/CD1/99 Balloons.lrc", "\xff\xfe[\0h\0i\0", 8, 50);
    CHECK(!symlink("..", in("music/deep/up")) && !symlink(in("music"), in("music/self")) && !symlink(in("other"), in("music/z")) &&
        !symlink(in("other/Shared"), in("music/a")) && !symlink(in("nowhere"), in("music/lost")) &&
        !symlink("../.git/objects/x.flac", in("music/deep/annex.flac")) && !symlink("now.flac", in("music/deep/twice.flac")));
    CHECK(!mkfifo(in("music/pipe.flac"), 0600) || errno == EACCES || errno == EPERM); // the shell user of Android may not create a pipe
    CHECK(!symlink(in("music"), in("root")));
    so_scan_root roots[2] = { { in("music"), true }, { in("other"), true } };
    for (u32 threads = 0; threads < 7; threads += 3) {
        lib_clear(&l);
        scan(&l, &so_system_files, roots, 1, false, threads, 0);
        CHECK(l.count == 8 && !l.problem, "%u files, %d", l.count, l.problem);
        CHECK(!strcmp(title_of(&l, "music/Artist/Album/CD1/01 - First Song.flac"), "First Song") &&
            find(&l, in("music/Artist/Album/CD1/01 - First Song.flac"))->number == 1);
        CHECK(!strcmp(title_of(&l, "music/Artist/Album/CD1/99 Balloons.flac"), "99 Balloons"));
        CHECK(!strcmp(title_of(&l, "music/Artist/Album/CD1/12. Twelve_things.flac"), "Twelve_things"));
        CHECK(!strcmp(title_of(&l, "music/Artist/Album/CD1/under_scores.flac"), "under scores"));
        CHECK(!strcmp(title_of(&l, "music/Artist/Album/CD1/caf\xe9.flac"), "café"));
        CHECK(!strcmp(title_of(&l, "music/a/s.flac"), "Shared"), "the first link in the order of names");
        CHECK(!strcmp(title_of(&l, "music/deep/annex.flac"), "Annexed"));
        item *t = find(&l, in("music/Artist/Album/CD1/99 Balloons.flac"));
        CHECK(!strcmp(t->cover, in("music/Artist/Album/cover.jpg")) && !strcmp(t->lyrics, "[hi") && t->added < so_date() - 4000);
        CHECK(l.again && !find(&l, in("music/deep/now.flac"))->stamp);
    }
    // Only the new file is read again. Then a new cover, and new lyrics.
    roots[0].fresh = false;
    scan(&l, &so_system_files, roots, 1, false, 2, 0);
    CHECK(l.put == 1 && l.asked == 8, "%u", l.put);
    put("music/Artist/Album/CD1/front.png", "x", 1, 50);
    scan(&l, &so_system_files, roots, 1, false, 2, 0);
    CHECK(l.put == 6 && !strcmp(find(&l, in("music/Artist/Album/CD1/99 Balloons.flac"))->cover, in("music/Artist/Album/CD1/front.png")), "%u", l.put);
    put("music/Artist/Album/CD1/01 - First Song.txt", "la", 2, 50);
    scan(&l, &so_system_files, roots, 1, false, 2, 0);
    CHECK(l.put == 2 && !strcmp(find(&l, in("music/Artist/Album/CD1/01 - First Song.flac"))->lyrics, "la"), "%u", l.put);
    // The folder is added through a link: the same files. Links to files inside it are still recognised as inside.
    lib_clear(&l);
    scan(&l, &so_system_files, &(so_scan_root){ in("root/"), true }, 1, false, 2, 0);
    CHECK(l.count == 8, "%u", l.count);
    // A folder inside another one is found once. A link whose target is missing for a while keeps its files.
    lib_clear(&l);
    CHECK(!unlink(in("music/lost")) && !symlink(in("other"), in("music/lost")));
    so_scan_root both[3] = { { in("music/Artist"), true }, { in("music"), true }, { in("other"), true } };
    scan(&l, &so_system_files, both, 3, false, 3, 0);
    CHECK(l.count == 8 && find(&l, in("other/Shared/s.flac")), "%u", l.count);
    lib_clear(&l);
    scan(&l, &so_system_files, both, 2, false, 3, 0);
    CHECK(find(&l, in("music/a/s.flac")) && l.count == 8, "%u", l.count);
    CHECK(!unlink(in("music/a")) && !symlink(in("not there"), in("music/a")));
    both[1].fresh = false;
    scan(&l, &so_system_files, both, 2, false, 0, 0);
    CHECK(find(&l, in("music/a/s.flac")) != NULL);
    // An empty folder in the place where a disk was mounted.
    char gone[700];
    snprintf(gone, sizeof gone, "rm -rf '%s'", in("other/Shared"));
    CHECK(!system(gone));
    // A link to /proc leads to the whole file system, once for every process.
    u32 before = l.count;
    CHECK(!symlink("/proc/self", in("music/a computer")));
    scan(&l, &so_system_files, both, 1, false, 0, 0);
    CHECK(l.count == before, "%u, not %u", l.count, before);
    unlink(in("music/a computer"));
    both[2].fresh = false;
    scan(&l, &so_system_files, &both[2], 1, false, 0, 0);
    CHECK(l.problem == SOTTO_NOT_FOUND);
    lib_clear(&l);
    // The file functions of the library itself.
    u8 *b = NULL; size_t n = 0;
    CHECK(!so_file_save(in("mine"), "abc", 3) && !so_file_save(in("mine"), "abcd", 4) && !so_file_load(in("mine"), 100, &b, &n) && n == 4 &&
        !memcmp(b, "abcd", 5));
    so_free(b);
    struct stat st; CHECK(!stat(in("mine"), &st) && (st.st_mode & 0777) == 0600);
    CHECK(so_file_load(in("mine"), 3, &b, &n) == SOTTO_BAD_FILE && !b && so_file_load(in("mine 2"), 3, &b, &n) == SOTTO_NOT_FOUND);
    if (geteuid()) { CHECK(so_file_save("/mine", "", 0) == SOTTO_NOT_ALLOWED); CHECK(so_folder_make("/proc/x/y")); }
    char command[700]; snprintf(command, sizeof command, "rm -rf '%s'", base); CHECK(!system(command));
    free(l.items);
    so_mutex_free(&l.lock);
}

static void texts(void) {
    static const struct {
        const char *in;
        size_t size;
        const char *out;
    } t[] = { { "abc", 3, "abc" }, { "\xef\xbb\xbf\xc3\xa9", 5, "é" }, { "\xe9\x80", 2, "é€" }, { "\xfe\xff\xd8\x3d\xde\x00\0A", 8, "😀A" },
        { "\xff\xfe\x3d\xd8", 4, "\xef\xbf\xbd" }, { "", 0, "" }, { "\xef\xbf\xbd", 3, "\xef\xbf\xbd" }, { "a\0b", 3, "ab" } };
    for (u32 i = 0; i < SO_LEN(t); i++) {
        u32 n;
        char *s = so_scan_text(t[i].in, t[i].size, &n);
        CHECK(s && n == strlen(t[i].out) && !strcmp(s, t[i].out), "%u: %s", i, s);
        so_free(s);
    }
}

static void no_memory(void) {
    node *a = add(&disk, "a", true);
    for (u32 i = 0; i < 3; i++) {
        char n[20];
        snprintf(n, sizeof n, "CD%u", i);
        node *d = add(a, n, true);
        add(d, "01 one.flac", false);
        add(d, "02 two.flac", false);
        add(d, "02 two.lrc", false);
    }
    add(a, "cover.jpg", false);
    lib l = { 0 };
    so_mutex_init(&l.lock);
    so_scan_root root = { "/a", false };
    scan(&l, &memory, &root, 1, false, 0, 0);
    CHECK(l.count == 6);
    for (u64 i = 1; i < 400; i++) { // a failure must never remove anything
        so_fail_alloc(i);
        scan(&l, &memory, &root, 1, i & 1, 0, 0);
        so_fail_alloc(0);
        CHECK(l.count == 6, "%u after failure %llu", l.count, (unsigned long long)i);
    }
    lib_clear(&l); free(l.items); drop(&disk); disk.child = NULL;
    so_mutex_free(&l.lock);
}

// The disk is away for a few calls in the middle of a scan and back before its end: nothing is removed. A folder that
// was really deleted is removed.
static struct { u32 calls, from, count; } gap;
static i32 gap_list(void *u, const char *path, sotto_file_add add, void *to) {
    u32 call = __atomic_add_fetch(&gap.calls, 1, __ATOMIC_RELAXED);
    return call >= gap.from && call < gap.from + gap.count ? SOTTO_NOT_FOUND : m_list(u, path, add, to);
}
static void away(void) {
    static const sotto_files files = { gap_list, m_open, m_read, m_close };
    node *a = add(&disk, "a", true);
    for (u32 i = 0; i < 6; i++) {
        char n[20];
        snprintf(n, sizeof n, "Album %u", i);
        node *d = add(a, n, true);
        add(d, "01 one.flac", false);
        add(d, "02 two.flac", false);
    }
    lib l = { 0 };
    so_mutex_init(&l.lock);
    so_scan_root root = { "/a", false };
    scan(&l, &memory, &root, 1, false, 0, 0);
    CHECK(l.count == 12);
    for (u32 threads = 0; threads < 5; threads += 2) for (u32 from = 1; from < 9; from++) for (u32 count = 1; count < 6; count++) {
        gap.calls = 0; gap.from = from; gap.count = count;
        scan(&l, &files, &root, 1, false, threads, 0);
        CHECK(l.count == 12, "%u of 12 tracks, %u threads, away for calls %u to %u", l.count, threads, from, from + count - 1);
        scan(&l, &memory, &root, 1, false, 0, 0);
    }
    // The host says that a folder is on a card that is out: its tracks stay, a deleted one goes, and it is no refusal.
    node *out = a->child, *deleted = out->next;
    out->problem = 1;
    out->next = deleted->next;
    drop(deleted);
    free(deleted);
    scan(&l, &memory, &root, 1, false, 0, 0);
    CHECK(l.count == 10 && l.problem == SOTTO_NOT_FOUND, "%u tracks, problem %d", l.count, l.problem);
    out->problem = 0;
    a->problem = 1; // everything is on it
    scan(&l, &memory, &root, 1, false, 0, 0);
    CHECK(l.count == 10 && l.problem == SOTTO_NOT_FOUND, "%u tracks, problem %d", l.count, l.problem);
    lib_clear(&l); free(l.items); drop(&disk); disk.child = NULL;
    so_mutex_free(&l.lock);
}

// A disk is mounted in a folder of the music, and is also in the list of folders itself. Without the disk, an empty
// folder is left there. The files must stay. The same holds for a link to the disk.
static void disk_in_a_folder(void) {
    node *a = add(&disk, "a", true), *b = add(add(a, "Disk", true), "Album", true);
    add(add(a, "Here", true), "01 one.flac", false); add(b, "02 two.flac", false);
    lib l = { 0 };
    so_mutex_init(&l.lock);
    for (u32 way = 0; way < 2; way++) for (u32 threads = 0; threads < 5; threads += 2) {
        so_scan_root roots[2] = { { way ? "/a/Disk" : "/a", false }, { way ? "/a" : "/a/Disk", false } };
        node *d = at_path("/a/Disk");
        scan(&l, &memory, roots, 2, false, threads, 0);
        CHECK(l.count == 2 && !l.problem, "%u", l.count);
        d->child = NULL;
        scan(&l, &memory, roots, 2, false, threads, 0);
        CHECK(l.count == 2 && l.problem == SOTTO_NOT_FOUND, "way %u, %u threads: %u of 2 tracks, %d", way, threads, l.count, l.problem);
        d->child = b;
    }
    lib_clear(&l); drop(&disk); disk.child = NULL;
    snprintf(base, sizeof base, "%s/sotto_disk_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(base)) abort();
    folder_new("music"); folder_new("disk/Album");
    music("disk/Album/one.flac", "One", 5000);
    CHECK(!symlink(in("disk"), in("music/link")));
    so_scan_root root = { in("music"), false };
    scan(&l, &so_system_files, &root, 1, false, 0, 0);
    CHECK(l.count == 1 && !unlink(in("disk/Album/one.flac")) && !rmdir(in("disk/Album")));
    scan(&l, &so_system_files, &root, 1, false, 0, 0);
    CHECK(l.count == 1, "a link to a disk that is not plugged in: %u", l.count);
    // One folder is added both by its name and through a link. Its files must always get the same paths, whichever
    // thread is first.
    folder_new("disk/Album"); music("disk/Album/one.flac", "One", 5000);
    for (u32 way = 0; way < 2; way++) for (u32 threads = 0; threads < 5; threads += 2) for (u32 round = 0; round < 20; round++) {
        so_scan_root roots[2] = { { in(way ? "music/link" : "disk"), false }, { in(way ? "disk" : "music/link"), false } };
        lib_clear(&l);
        scan(&l, &so_system_files, roots, 2, false, threads, 0);
        CHECK(l.count == 1 && find(&l, in("disk/Album/one.flac")), "way %u, %u threads: %s", way, threads, l.count ? l.items[0].path : "nothing");
    }
    char command[700]; snprintf(command, sizeof command, "rm -rf '%s'", base); CHECK(!system(command));
    lib_clear(&l); free(l.items);
    so_mutex_free(&l.lock);
}

// A disk is mounted in a folder of the music and is not in the list itself. When it is unplugged, the empty folder must
// not look like one whose files were deleted.
extern u64 (*so_scan_disk_of)(const char *path);
static bool hangs;
static u32 pulled; // 1: before its folder is read, 2: after
static u64 disk_at(const char *path) { return __atomic_load_n(&hangs, __ATOMIC_ACQUIRE) && under(path, "/a/x/Disk") ? 2 : 1; }
static i32 pulled_list(void *u, const char *path, sotto_file_add add_, void *to) { // unplugs the disk just before or after its first folder is read
    if (!pulled || strcmp(path, "/a/x/Disk")) return m_list(u, path, add_, to);
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER; // several threads may ask
    pthread_mutex_lock(&one);
    bool out = hangs;
    if (out && pulled == 1) at_path(path)->child = NULL;
    i32 r = m_list(u, path, add_, to);
    if (out) { at_path(path)->child = NULL; __atomic_store_n(&hangs, false, __ATOMIC_RELEASE); }
    pthread_mutex_unlock(&one);
    return r;
}
static void disk_that_hangs(void) {
    static const sotto_files files = { pulled_list, m_open, m_read, m_close };
    node *a = add(&disk, "a", true), *d = add(add(a, "x", true), "Disk", true), *b = add(d, "Album", true);
    add(add(a, "Here", true), "01 one.flac", false); add(b, "02 two.flac", false);
    lib l = { 0 };
    so_mutex_init(&l.lock);
    so_scan_root root = { "/a", false };
    so_scan_disk_of = disk_at;
    for (u32 threads = 0; threads < 5; threads += 2) {
        lib_clear(&l);
        hangs = true; d->child = b;
        scan(&l, &memory, &root, 1, false, threads, 0);
        CHECK(l.count == 2 && l.disks && !strcmp(l.disks, "/a/x/Disk\n"), "%u, %s", l.count, l.disks);
        hangs = false; d->child = NULL;
        for (u32 i = 0; i < 2; i++) {
            scan(&l, &memory, &root, 1, i, threads, 0);
            CHECK(l.count == 2 && !strcmp(l.disks, "/a/x/Disk\n"), "not plugged in: %u of 2", l.count);
        }
        hangs = true; d->child = b;
        scan(&l, &memory, &root, 1, false, threads, 0);
        CHECK(l.count == 2 && !l.put);
        for (pulled = 1; pulled < 3; pulled++) {
            hangs = true; d->child = b;
            scan(&l, &files, &root, 1, false, threads, 0);
            CHECK(l.count == 2 && !hangs, "pulled out in the middle, %u: %u of 2", pulled, l.count);
        }
        pulled = 0;
        hangs = true; // the disk is there, and its files were deleted
        scan(&l, &memory, &root, 1, false, threads, 0);
        CHECK(l.count == 1, "%u", l.count);
        hangs = false; d->child = b; // from now on this is an ordinary folder
        scan(&l, &memory, &root, 1, false, threads, 0);
        CHECK(l.count == 2 && !*l.disks, "%s", l.disks);
        d->child = NULL;
        scan(&l, &memory, &root, 1, false, threads, 0);
        CHECK(l.count == 1, "%u", l.count);
    }
    d->child = b;
    so_scan_disk_of = NULL;
    lib_clear(&l); free(l.items); drop(&disk); disk.child = NULL;
    so_mutex_free(&l.lock);
}

// The same on Windows, where a disk mounted in a folder appears as a link (see files.c). Without the disk, the folder
// is empty or cannot be listed.
static u32 windows; // 1: the disk is there, 2: the folder is empty, 3: it cannot be listed
typedef struct add_to { sotto_file_add add; void *to; } add_to;
static void windows_add(void *to, const char *path, i32 what, u64 size, i64 modified) {
    const add_to *p = to;
    p->add(p->to, path, what | (strcmp(path, "/a/x/Disk") ? 0 : SO_IS_LINK), size, modified);
}
static i32 windows_list(void *u, const char *path, sotto_file_add add_, void *to) {
    if (!strncmp(path, "/a/x/Disk", 9) && windows > 1) return windows == 2 && !path[9] ? SOTTO_OK : SOTTO_NOT_FOUND;
    add_to p = { add_, to };
    return m_list(u, path, windows_add, &p);
}
static u64 no_disks(const char *path) { (void)path; return 0; }
static void disk_that_hangs_in_windows(void) {
    static const sotto_files files = { windows_list, m_open, m_read, m_close };
    node *a = add(&disk, "a", true), *d = add(add(a, "x", true), "Disk", true), *b = add(d, "Album", true);
    add(add(a, "Here", true), "01 one.flac", false); add(b, "02 two.flac", false);
    lib l = { 0 };
    so_mutex_init(&l.lock);
    so_scan_root root = { "/a", false };
    so_scan_disk_of = no_disks;
    for (u32 threads = 0; threads < 5; threads += 2) for (u32 away = 2; away < 4; away++) {
        lib_clear(&l);
        windows = 1;
        scan(&l, &files, &root, 1, false, threads, 0);
        CHECK(l.count == 2, "%u", l.count);
        windows = away;
        for (u32 i = 0; i < 2; i++) {
            scan(&l, &files, &root, 1, i, threads, 0);
            CHECK(l.count == 2, "Windows, away as %u, %u threads: %u of 2", away, threads, l.count);
        }
        windows = 1; // the disk is back; some of its files were deleted elsewhere
        d->child = NULL; add(d, "03 three.flac", false);
        scan(&l, &files, &root, 1, false, threads, 0);
        CHECK(l.count == 2 && find(&l, "/a/x/Disk/03 three.flac") && !find(&l, "/a/x/Disk/Album/02 two.flac"), "%u", l.count);
        drop(d->child); free(d->child); d->child = b;
    }
    so_scan_disk_of = NULL;
    lib_clear(&l); free(l.items); drop(&disk); disk.child = NULL;
    so_mutex_free(&l.lock);
}

// Pictures and files with typical names from real collections.
static void names_of_people(void) {
    static const struct {
        const char *folder, *picture;
    } covers[] = { { "1980 - Back in Black", "Back in Black.jpg" }, { "Daft Punk - Discovery (2001)", "Discovery.jpg" },
        { "Nickelback - Silver Side Up", "Nickelback.jpg" }, { "Disco Inferno", "disco.png" }, { "Donuts", "DISCOGS_12345.jpg" }, { "PB", "Playback.jpg" } };
    static const struct {
        const char *file, *title;
        u32 number;
    } titles[] = { { "1-01 Speak to Me.flac", "Speak to Me", 1 }, { "1-02 On the Run.flac", "On the Run", 2 }, { "2-01 Time.flac", "Time", 1 },
        { "7 - 11.flac", "11", 7 } };
    snprintf(base, sizeof base, "%s/sotto_names_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(base)) abort();
    char path[600];
    for (u32 i = 0; i < SO_LEN(covers); i++) {
        snprintf(path, sizeof path, "music/%s", covers[i].folder); folder_new(path);
        snprintf(path, sizeof path, "music/%s/1.flac", covers[i].folder); music(path, "x", 5000);
        snprintf(path, sizeof path, "music/%s/%s", covers[i].folder, covers[i].picture); put(path, "\xff\xd8", 2, 50);
    }
    folder_new("music/Two/CD1"); folder_new("music/Moon"); folder_new("music/shut");
    music("music/Two/CD1/1.flac", "x", 5000); put("music/Two/cover.jpg", "\xff\xd8", 2, 50); put("music/Two/CD1/label.jpg", "\xff\xd8", 2, 50);
    for (u32 i = 0; i < SO_LEN(titles); i++) { snprintf(path, sizeof path, "music/Moon/%s", titles[i].file); music(path, "", 5000); }
    music("music/shut/1.flac", "Kept", 5000);
    lib l = { 0 };
    so_mutex_init(&l.lock);
    so_scan_root root = { in("music"), true };
    scan(&l, &so_system_files, &root, 1, false, 2, 0);
    for (u32 i = 0; i < SO_LEN(covers); i++) {
        snprintf(path, sizeof path, "music/%s/1.flac", covers[i].folder);
        item *t = find(&l, in(path));
        snprintf(path, sizeof path, "music/%s/%s", covers[i].folder, covers[i].picture);
        CHECK(t && !strcmp(t->cover, in(path)), "%s: '%s'", covers[i].folder, t ? t->cover : "no track");
    }
    CHECK(!strcmp(find(&l, in("music/Two/CD1/1.flac"))->cover, in("music/Two/cover.jpg")), "%s", find(&l, in("music/Two/CD1/1.flac"))->cover);
    for (u32 i = 0; i < SO_LEN(titles); i++) {
        snprintf(path, sizeof path, "music/Moon/%s", titles[i].file);
        item *t = find(&l, in(path));
        CHECK(t && !strcmp(t->title, titles[i].title) && t->number == titles[i].number, "%s: '%s' %u", titles[i].file, t ? t->title : "", t ? t->number : 0);
    }
    // A folder that can be listed but not entered: its files stay.
    u32 before = l.count;
    root.fresh = false;
    for (u32 mode = 0; mode <= 0444 && geteuid(); mode += 0444) {
        CHECK(!chmod(in("music/shut"), mode));
        scan(&l, &so_system_files, &root, 1, false, 2, 0);
        CHECK(l.count == before && l.problem, "%o: %u of %u, %d", mode, l.count, before, l.problem);
    }
    CHECK(!chmod(in("music/shut"), 0700));
    char command[700]; snprintf(command, sizeof command, "rm -rf '%s'", base); CHECK(!system(command));
    lib_clear(&l); free(l.items);
    so_mutex_free(&l.lock);
}

int main(int argc, char **argv) {
    if (argc > 2) seed = strtoull(argv[2], NULL, 10);
    texts();
    no_memory();
    away();
    disk_in_a_folder();
    disk_that_hangs();
    disk_that_hangs_in_windows();
    model(argc > 1 ? (u32)atoi(argv[1]) : 2000);
    real_files();
    names_of_people();
    return test_end("scan");
}
