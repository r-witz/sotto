// Scans the folders of the music library: lists them, finds new and changed files, reads their tags, covers and lyrics.
// The tag formats are in tags*.c; what is done with the tracks is up to so_scan_env.
#include "scan.h"
#include "files.h"
#include "tags.h"
#include "text.h"
#include <stdio.h>
#include <stdlib.h>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

// How the work is shared: folders wait on a stack, so they are visited depth first and in order. Files that must be
// read wait in batches, one for each folder. A thread takes a folder or a few files, works on it without the lock, and
// hands in what it found.
// Links to folders wait until every real folder was seen. A folder is therefore always found under its own path,
// whatever the threads do, and one that is reached twice, or in a circle, is visited once.

#define VERSION 3           // of the way files are read. Raising it makes the next scan read every file again
#define CHUNK 8             // how many files a thread reads before it hands them in
#define DEEPEST 60          // levels of folders; a limit for hosts that do not know about links
#define YOUNG 10            // seconds: a file younger than this may still be growing
#define LARGEST_TEXT (256 << 10)

typedef struct so_picture_file { char *path; u64 mark, size; } so_picture_file; // path NULL: no picture. mark changes when the picture does
typedef struct so_folder {
    struct so_folder *next;
    char *path, *real;          // the path without links; NULL when it is the same
    so_picture_file cover;      // the cover of the folder above, when this folder is one of its discs
    u64 disk, above;            // the disks that this folder and the folder above are on; 0: not known
    u32 depth, root;
    bool link, hangs;           // hangs: another disk was mounted here at the last scan
} so_folder;
typedef struct so_more { i64 modified; const char *lyrics; } so_more;
typedef struct so_batch {
    struct so_batch *next;
    char *text;                 // holds all paths
    so_scan_file *files;
    so_more *more;              // more about the same files
    so_picture_file cover;
    u32 count, taken, left;     // left: files that are neither read nor given up yet
    bool fresh;
} so_batch;
// A folder on which another disk is mounted. here: in this scan too. over: it has become an ordinary folder.
typedef struct so_disk { char *path; bool here, over; } so_disk;
typedef struct so_root { char *path, *real; bool fresh, known, any; i32 problem; } so_root; // any: the folder had something in it

struct so_scan {
    so_scan_env env;
    bool thorough, links_known;
    so_root *roots;
    u32 root_count;
    so_thread threads[16];
    u32 thread_count;

    so_mutex lock;              // protects everything below
    so_cond more;
    so_folder *folders, *links, *links_next; // links: being visited now, in order. links_next: found meanwhile
    so_batch *first, *last;
    u64 *seen;                  // hashes of the real paths of the folders already visited
    u32 seen_count, seen_mask;
    u32 active, listing, done, total, unreadable, young;
    i32 problem;
    so_disk *disks; u32 disk_count, disk_room; // only a few. Their paths stay until the end
    u32 vanished;               // folders that were listed by their parent but were gone when opened
    bool stop, over;
};

// ---- Names ----
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool digit(char c) { return c >= '0' && c <= '9'; }
static so_str after_slash(so_str path) {
    u32 i = path.size;
    while (i && path.at[i - 1] != '/') i--;
    return (so_str){ path.at + i, path.size - i };
}
static so_str ending(so_str name) { // including its dot
    u32 i = name.size;
    while (i > 1 && name.at[i - 1] != '.') i--;
    return i > 1 ? (so_str){ name.at + i - 1, name.size - i + 1 } : (so_str){ name.at + name.size, 0 };
}
static so_str without_ending(so_str name) { return (so_str){ name.at, name.size - ending(name).size }; }
static bool same_letters(so_str a, const char *b) { // b must be in lower case
    for (u32 i = 0; i < a.size; i++) if (lower(a.at[i]) != b[i]) return false; // also stops at the end of b
    return !b[a.size];
}
static bool has(so_str a, const char *b) {
    u32 n = (u32)strlen(b);
    for (u32 i = 0; i + n <= a.size; i++) if (same_letters((so_str){ a.at + i, n }, b)) return true;
    return false;
}
static bool one_of(so_str a, const char *const *list, u32 count) {
    for (u32 i = 0; i < count; i++) if (same_letters(a, list[i])) return true;
    return false;
}

// Hidden files, recycle bins, and what systems and servers put beside the music. "...And Justice for All" and ".38
// Special" are music.
static bool is_skipped(so_str name) {
    static const char *const names[] = { "..", "$recycle.bin", "system volume information", "@eadir", "#recycle", "lost+found" };
    return (name.at[0] == '.' && name.at[1] != '.' && !digit(name.at[1])) || one_of(name, names, SO_LEN(names));
}
static bool letter(char c) { return (lower(c) >= 'a' && lower(c) <= 'z') || c & 0x80; }
// Finds a whole word, also when it is joined to a related one ("cdback", "AlbumArtSmall"), but not in "Backstreet" or
// "Discovery".
static bool has_word(so_str a, const char *b) {
    static const char *const joined[] = { "cover", "cd", "album", "art", "side", "scan", "card", "back", "inlay", "tray", "disc", "booklet", "front" };
    u32 n = (u32)strlen(b);
    for (u32 i = 0; i + n <= a.size; i++) {
        if (!same_letters((so_str){ a.at + i, n }, b)) continue;
        u32 from = i, to = i + n;
        for (u32 k = 0; k < SO_LEN(joined); k++) {
            u32 m = (u32)strlen(joined[k]);
            if (from >= m && same_letters((so_str){ a.at + from - m, m }, joined[k])) { from -= m; k = UINT32_MAX; }
            else if (to + m <= a.size && same_letters((so_str){ a.at + to, m }, joined[k])) { to += m; k = UINT32_MAX; }
        }
        if ((!from || !letter(a.at[from - 1])) && (to == a.size || !letter(a.at[to]))) return true;
    }
    return false;
}
// How likely a picture shows the front of the album. 0: it does not. 1: use it only when there is no other.
static u32 cover_points(so_str path, so_str folder) {
    static const char *const not_front[] = { "back", "rear", "inlay", "inside", "booklet", "tray", "matrix", "disc", "small" };
    so_str name = without_ending(after_slash(path));
    if (same_letters(name, "cover")) return 9;
    if (same_letters(name, "front")) return 8;
    if (same_letters(name, "folder")) return 7;
    if (same_letters(name, "album") || same_letters(name, "albumart")) return 6;
    if (so_str_same(name, folder)) return 5;
    // A word that is also in the name of the folder says nothing: "Back in Black.jpg" in "Back in Black".
    for (u32 i = 0; i < SO_LEN(not_front); i++) if (has_word(name, not_front[i]) && !has_word(folder, not_front[i])) return 0;
    return has(name, "front") ? 4 : has(name, "cover") ? 3 : has(name, "albumart") ? 2 : 1;
}

char *so_scan_text(const void *bytes, size_t size, u32 *length) {
    // The characters that Windows-1252 has at 0x80 to 0x9f.
    static const u16 high[32] = { 0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
        0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178 };
    const u8 *in = bytes;
    char *out = size < UINT32_MAX / 4 ? so_alloc(size * 3 + 1, 1) : NULL; // one byte becomes at most 3
    u32 n = 0;
    *length = 0;
    if (!out) return NULL;
    if (size >= 2 && ((in[0] == 0xff && in[1] == 0xfe) || (in[0] == 0xfe && in[1] == 0xff))) {
        bool big = in[0] == 0xfe;
        for (size_t i = 2; i + 1 < size; i += 2) {
            u32 c = big ? so_b16(in + i) : so_l16(in + i);
            if (c >= 0xd800 && c < 0xdc00 && i + 3 < size) {
                u32 d = big ? so_b16(in + i + 2) : so_l16(in + i + 2);
                if (d >= 0xdc00 && d < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); i += 2; }
            }
            if (c) n += so_utf8_put(out + n, c);
        }
    } else {
        if (size >= 3 && in[0] == 0xef && in[1] == 0xbb && in[2] == 0xbf) { in += 3; size -= 3; }
        bool valid = true;
        for (const char *at = (const char *)in, *end = at + size; at < end && valid;) {
            const char *before = at;
            // U+FFFD is also what broken bytes give, but a real one is 3 bytes long.
            valid = so_utf8_next(&at, end) != 0xfffd || at - before == 3;
        }
        for (size_t i = 0; i < size; i++) {
            if (!in[i]) continue;
            if (valid || in[i] < 0x80) out[n++] = (char)in[i];
            else n += so_utf8_put(out + n, in[i] < 0xa0 ? high[in[i] - 0x80] : in[i]);
        }
    }
    *length = n;
    return out;
}

// ---- Small things ----
static char *copy(const char *text, size_t size) {
    char *p = so_alloc(size + 1, 1);
    if (p) memcpy(p, text, size);
    return p;
}
static void free_folder(so_folder *f) {
    if (!f) return;
    so_free(f->path);
    so_free(f->real);
    so_free(f->cover.path);
    so_free(f);
}
static void free_batch(so_batch *b) {
    if (!b) return;
    so_free(b->text);
    so_free(b->files);
    so_free(b->more);
    so_free(b->cover.path);
    so_free(b);
}
// Allows for a date slightly in the future: the clock of the computer that wrote the file may be ahead of ours.
static bool is_young(i64 modified) { i64 now = so_date(); return modified > now - YOUNG && modified < now + 600; }

// Call with the lock. Adds a folder to those visited; false when it was there already. Out of memory, it says that the
// folder is new: visiting one twice does no harm.
static bool see(so_scan *s, const char *real) {
    u64 hash = so_hash(real, strlen(real), 1) | 1;
    if (!s->seen || (u64)s->seen_count * 4 >= (u64)s->seen_mask * 3) {
        u32 room = s->seen ? (s->seen_mask + 1) * 2 : 256;
        u64 *seen = so_alloc(room, sizeof *seen);
        if (!seen) return true;
        for (u32 i = 0; s->seen && i <= s->seen_mask; i++) if (s->seen[i]) {
            u32 j = (u32)(s->seen[i] >> 32) & (room - 1);
            while (seen[j]) j = (j + 1) & (room - 1);
            seen[j] = s->seen[i];
        }
        so_free(s->seen);
        s->seen = seen;
        s->seen_mask = room - 1;
    }
    u32 i = (u32)(hash >> 32) & s->seen_mask;
    for (; s->seen[i]; i = (i + 1) & s->seen_mask) if (s->seen[i] == hash) return false;
    s->seen[i] = hash;
    s->seen_count++;
    return true;
}

// ---- Listing a folder ----
typedef enum { MUSIC, PICTURE, LYRICS, FOLDER } so_type;
typedef struct so_entry { union { size_t at; const char *path; }; u32 size; so_type type; bool link; u64 bytes; i64 modified; } so_entry;
typedef struct so_listing { char *text; u32 text_room, text_size; so_entry *entries; u32 count, room; bool any, no_media, no_memory; } so_listing;

static void add_entry(void *to, const char *path, i32 is_folder, u64 bytes, i64 modified) {
    static const char *const pictures[] = { ".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp" }, *const lyrics[] = { ".lrc", ".txt" };
    so_listing *l = to;
    so_str p = so_str_of(path), name = after_slash(p), end = ending(name);
    l->any = true;
    if (!name.size) return;
    if (same_letters(name, ".nomedia")) l->no_media = true;
    if (is_skipped(name)) return;
    so_type type;
    if (is_folder & SO_IS_FOLDER) type = FOLDER;
    else if (so_tags_is_music(p)) type = MUSIC;
    else if (bytes && one_of(end, pictures, SO_LEN(pictures))) type = PICTURE;
    else if (bytes && bytes <= LARGEST_TEXT && one_of(end, lyrics, SO_LEN(lyrics))) type = LYRICS;
    else return;
    if (!so_reserve(&l->text, &l->text_room, (u64)l->text_size + p.size + 1) || !so_reserve(&l->entries, &l->room, (u64)l->count + 1)) {
        l->no_memory = true;
        return;
    }
    memcpy(l->text + l->text_size, path, (size_t)p.size + 1);
    l->entries[l->count++] = (so_entry){
        .at = l->text_size, .size = p.size, .type = type, .link = is_folder & SO_IS_LINK, .bytes = bytes, .modified = modified
    };
    l->text_size += p.size + 1;
}
static int by_path(const void *a, const void *b) {
    const so_entry *x = a, *y = b;
    return x->type != y->type ? (x->type > y->type) - (x->type < y->type) : strcmp(x->path, y->path);
}

static u64 mark_of(const so_entry *e) { u64 v[2] = { e->bytes, (u64)e->modified }; return so_hash(v, sizeof v, so_hash(e->path, e->size, 2)); }

static bool copy_picture(so_picture_file *to, const so_picture_file *from) {
    *to = *from;
    return !from->path || (to->path = copy(from->path, strlen(from->path)));
}
// Finds the front of the album among the pictures of a folder. above: this is the folder of a disc, and the folder
// above has a cover. false: no memory.
static bool find_cover(const so_entry *e, u32 count, so_str folder, bool above, so_picture_file *out) {
    const so_entry *best = NULL;
    u32 most = 0;
    for (u32 i = 0; i < count; i++) {
        u32 points = cover_points((so_str){ e[i].path, e[i].size }, folder);
        if (points > most || (best && points == most && e[i].bytes > best->bytes)) { most = points; best = &e[i]; }
    }
    if (!best || (most == 1 && (count > 1 || above))) return true;
    *out = (so_picture_file){ copy(best->path, best->size), mark_of(best), best->bytes };
    return out->path != NULL;
}
// The lyrics file with the same name as a music file, .lrc before .txt.
static const so_entry *find_lyrics(const so_entry *e, u32 count, so_str path) {
    so_str base = { path.at, path.size - ending(path).size };
    u32 low = 0, high = count;
    while (low < high) { // finds the first one that does not come before the name and its dot
        u32 middle = low + (high - low) / 2;
        int order = strncmp(e[middle].path, base.at, base.size);
        if (order < 0 || (!order && (u8)e[middle].path[base.size] < '.')) low = middle + 1; else high = middle;
    }
    const so_entry *found = NULL;
    for (; low < count && !strncmp(e[low].path, base.at, base.size) && e[low].path[base.size] == '.'; low++)
        if (e[low].size == base.size + 4 && (!found || lower(e[low].path[base.size + 1]) == 'l')) found = &e[low];
    return found;
}

// Makes a batch of the files that must be read, in order. NULL when there are none, or no memory (see *problem).
static so_batch *batch_of(so_scan *s, so_listing *l, u32 music, u32 pictures, u32 lyrics, so_folder *f, i32 *problem) {
    so_batch *b = so_alloc(1, sizeof *b);
    *problem = SOTTO_NO_MEMORY;
    if (!b || !(b->files = so_alloc(music, sizeof *b->files)) || !(b->more = so_alloc(music, sizeof *b->more)) ||
        !find_cover(l->entries + music, pictures, after_slash(so_str_of(f->path)), f->cover.path, &b->cover) ||
        (!b->cover.path && !copy_picture(&b->cover, &f->cover))) { free_batch(b); return NULL; }
    b->fresh = s->roots[f->root].fresh;
    for (u32 i = 0; i < music; i++) {
        const so_entry *e = &l->entries[i], *t = find_lyrics(l->entries + music + pictures, lyrics, (so_str){ e->path, e->size });
        u64 v[5] = { VERSION, e->bytes, (u64)e->modified, b->cover.mark, t ? mark_of(t) : 0 };
        b->files[i] = (so_scan_file){ { e->path, e->size }, e->bytes, (i64)(so_hash(v, sizeof v, 3) >> 1 | 1), false };
        b->more[i] = (so_more){ e->modified, t ? t->path : NULL };
    }
    if (!s->thorough) for (u32 i = 0; i < music; i += 256) s->env.known(s->env.user, b->files + i, SO_MIN(music - i, 256u));
    *problem = SOTTO_OK;
    for (u32 i = 0; i < music; i++) if (!b->files[i].known) { b->files[b->count] = b->files[i]; b->more[b->count++] = b->more[i]; }
    b->left = b->count;
    b->text = l->text; // the paths point into it
    l->text = NULL;
    if (!b->count) { free_batch(b); return NULL; }
    return b;
}

// Does this link lead to a file that is also found under its own path?
static bool is_found_elsewhere(so_scan *s, const char *link) {
    char *real = so_file_real(link);
    bool found = false;
    for (u32 i = 0; real && !found && i < s->root_count; i++) {
        size_t n = s->roots[i].real ? strlen(s->roots[i].real) : 0;
        if (!n || strncmp(real, s->roots[i].real, n) || real[n] != '/') continue;
        found = true;
        for (const char *p = real + n, *end; *p && found; p = end) { // git-annex keeps the files in a hidden folder, which is skipped
            end = p + 1 + strcspn(p + 1, "/");
            found = end > p + 1 && !is_skipped((so_str){ p + 1, (u32)(end - p - 1) });
        }
    }
    so_free(real);
    return found;
}

static so_folder *folder_of(so_scan *s, const so_folder *above, const so_entry *e, const so_picture_file *cover) {
    so_folder *f = so_alloc(1, sizeof *f);
    if (!f || !(f->path = copy(e->path, e->size))) goto failed;
    f->depth = above->depth + 1;
    f->root = above->root;
    f->link = e->link;
    f->above = above->disk;
    if (e->link && s->links_known) f->real = so_file_real(f->path); // NULL: it leads nowhere, which listing will find out
    else if (above->real) {
        so_str name = after_slash((so_str){ e->path, e->size });
        size_t n = strlen(above->real);
        if (!(f->real = so_alloc(n + name.size + 2, 1))) goto failed;
        memcpy(f->real, above->real, n);
        f->real[n] = '/';
        memcpy(f->real + n + 1, name.at, name.size);
    }
    if (so_disc_folder(after_slash((so_str){ e->path, e->size })) && !copy_picture(&f->cover, cover)) goto failed;
    return f;
failed:
    free_folder(f);
    return NULL;
}

static bool is_known(const so_root *root) { return !root->fresh || root->known; }

// ---- Disks mounted in a folder of the music ----
// Without its disk such a folder is empty, just like one whose files were deleted. The only difference is that a disk
// was there before, so the library remembers these folders.
#if defined(SO_TEST)
u64 (*so_scan_disk_of)(const char *path); // tests have no real disks
#endif
static u64 disk_of(const so_scan *s, const char *path) {
#if defined(SO_TEST)
    if (so_scan_disk_of) return so_scan_disk_of(path);
#endif
#if defined(_WIN32)
    (void)s; (void)path; // a mounted disk is a link on Windows
    return 0;
#else
    struct stat st;
    return s->links_known && !stat(path, &st) ? (u64)st.st_dev + 1 : 0;
#endif
}
static bool add_disk(so_scan *s, const char *path, size_t size, bool here) { // call with the lock
    if (memchr(path, '\n', size)) return true;
    if (!so_reserve(&s->disks, &s->disk_room, (u64)s->disk_count + 1)) return false;
    so_disk d = { copy(path, size), here, false };
    if (d.path) s->disks[s->disk_count++] = d;
    return d.path;
}
// Notes whether another disk is mounted on this folder, or was at the last scan. any: the folder is not empty. false:
// no memory.
static bool look_at_disk(so_scan *s, so_folder *f, bool any) {
    if (!f->depth || f->link) return true;
    bool ok = true, other = f->disk && f->above && f->disk != f->above;
    if (other && !any && disk_of(s, f->path) == f->above) f->hangs = true; // unplugged while the folder was being read
    so_lock(&s->lock);
    so_disk *d = s->disks, *end = d + s->disk_count;
    while (d < end && strcmp(d->path, f->path)) d++;
    if (other && d == end) ok = add_disk(s, f->path, strlen(f->path), true);
    else if (other) d->here = true;
    else if (d < end && any) d->over = true;
    else if (d < end) f->hangs = true;
    so_unlock(&s->lock);
    return ok;
}
char *so_scan_disks(so_scan *s) {
    size_t size = 1;
    so_lock(&s->lock);
    for (u32 i = 0; i < s->disk_count; i++) if (!s->disks[i].over) size += strlen(s->disks[i].path) + 1;
    char *out = so_alloc(size, 1), *to = out;
    for (u32 i = 0; out && i < s->disk_count; i++) if (!s->disks[i].over) {
        size_t n = strlen(s->disks[i].path);
        memcpy(to, s->disks[i].path, n);
        to[n] = '\n';
        to += n + 1;
    }
    so_unlock(&s->lock);
    return out;
}

static i32 list_folder(so_scan *s, so_folder *f) {
    so_listing l = { 0 };
    so_batch *b = NULL;
    so_folder *folders = NULL, *links = NULL;
    u32 count[4] = { 0 };
    f->disk = disk_of(s, f->path);
    i32 r = s->env.files->list(s->env.files_user, f->path, add_entry, &l);
    if (l.no_memory) r = SOTTO_NO_MEMORY;
    // A disk that is not plugged in often leaves an empty folder behind.
    if (!r && !look_at_disk(s, f, l.any)) r = SOTTO_NO_MEMORY;
    if (!r && !l.any && (f->depth ? f->link || f->hangs : is_known(&s->roots[f->root]))) r = SOTTO_NOT_FOUND;
    if (!f->depth) s->roots[f->root].any = l.any;
    if (r || l.no_media) goto end;
    u32 kept = 0;
    for (u32 i = 0; i < l.count; i++) {
        so_entry e = l.entries[i];
        e.path = l.text + e.at;
        if (e.link && e.type == MUSIC && s->links_known && is_found_elsewhere(s, e.path)) continue;
        count[e.type]++;
        l.entries[kept++] = e;
    }
    if (kept > 1) qsort(l.entries, kept, sizeof *l.entries, by_path);
    const so_entry *pictures = l.entries + count[MUSIC], *deeper = pictures + count[PICTURE] + count[LYRICS];
    if (count[FOLDER] && f->depth < DEEPEST) {
        so_picture_file cover = { 0 };
        if (!find_cover(pictures, count[PICTURE], after_slash(so_str_of(f->path)), false, &cover)) r = SOTTO_NO_MEMORY;
        for (u32 i = count[FOLDER]; i-- && !r;) { // starts with the last one, because each goes to the front of its list
            so_folder *n = folder_of(s, f, &deeper[i], &cover);
            if (!n) { r = SOTTO_NO_MEMORY; break; }
            so_folder **to = deeper[i].link ? &links : &folders;
            n->next = *to;
            *to = n;
        }
        so_free(cover.path);
    }
    if (count[MUSIC] && !r) b = batch_of(s, &l, count[MUSIC], count[PICTURE], count[LYRICS], f, &r);
end:
    so_lock(&s->lock);
    if (!r) {
        s->total += count[MUSIC];
        s->done += count[MUSIC] - (b ? b->count : 0);
        if (b) { if (s->last) s->last->next = b; else s->first = b; s->last = b; }
        for (so_folder *n; (n = links);) { links = n->next; n->next = s->links_next; s->links_next = n; }
        if (folders) { so_folder *n = folders; while (n->next) n = n->next; n->next = s->folders; s->folders = folders; folders = NULL; }
    }
    so_unlock(&s->lock);
    for (so_folder *n; (n = folders);) { folders = n->next; free_folder(n); }
    for (so_folder *n; (n = links);) { links = n->next; free_folder(n); }
    so_free(l.text);
    so_free(l.entries);
    return r;
}

static void any_entry(void *to, const char *path, i32 is_folder, u64 size, i64 modified) {
    (void)path;
    (void)is_folder;
    (void)size;
    (void)modified;
    *(bool *)to = true;
}
// When a folder vanished during the scan, was only that folder deleted, or was the disk unplugged? In the second case
// the root is gone or empty too.
static void look_again(so_scan *s, so_root *root) {
    bool any = false;
    i32 r = s->env.files->list(s->env.files_user, root->path, any_entry, &any);
    if (!r && (!root->any || any)) return;
    so_lock(&s->lock);
    root->problem = r < 0 ? r : SOTTO_NOT_FOUND;
    so_unlock(&s->lock);
    s->env.spare(s->env.user, so_str_of(root->path));
}
// The same for disks mounted in folders: the one that holds path, or all of them when path is NULL.
static void look_at_disks_again(so_scan *s, const char *path) {
    for (u32 i = 0;; i++) {
        bool any = false;
        so_lock(&s->lock);
        const char *disk = i < s->disk_count ? s->disks[i].path : NULL;
        bool here = disk && s->disks[i].here;
        so_unlock(&s->lock);
        if (!disk) return;
        size_t n = strlen(disk);
        if (!here || (path && (strncmp(path, disk, n) || (path[n] && path[n] != '/')))) continue;
        if (s->env.files->list(s->env.files_user, disk, any_entry, &any) || !any) s->env.spare(s->env.user, so_str_of(disk));
    }
}
// Called as soon as a folder has vanished, because the disk may be back by the end of the scan. It may even be back
// already: then the folder is there again. Only the first LOOKS folders are checked like this, not thousands of deleted
// ones.
#define LOOKS 64
static void did_vanish(so_scan *s, const so_folder *f) {
    bool any = false;
    look_again(s, &s->roots[f->root]);
    look_at_disks_again(s, f->path);
    if (!s->env.files->list(s->env.files_user, f->path, any_entry, &any)) s->env.spare(s->env.user, so_str_of(f->path));
}

// For a root that was already visited as a folder of another root. An empty folder means nothing there, but an empty
// root means that its disk is not plugged in.
static i32 look_at_root(so_scan *s, so_root *root) {
    bool any = false;
    i32 r = s->env.files->list(s->env.files_user, root->path, any_entry, &any);
    root->any = any;
    return !r && !any && is_known(root) ? SOTTO_NOT_FOUND : r;
}

static void scan_folder(so_scan *s, so_folder *f) {
    const char *real = f->real ? f->real : f->path;
    so_lock(&s->lock);
    bool new = see(s, real);
    so_unlock(&s->lock);
    i32 r = new ? list_folder(s, f) : f->depth ? SOTTO_OK : look_at_root(s, &s->roots[f->root]);
    bool out = r > 0; // see `list` of sotto_files
    if (out) r = SOTTO_NOT_FOUND;
    if (r && !f->depth) s->roots[f->root].problem = r; // no lock: a root is one folder, so only this thread writes here
    // A folder that vanished was deleted. A whole root, or the target of a link, is more likely on a disk that is not
    // plugged in.
    if (r && (r != SOTTO_NOT_FOUND || out || !f->depth || f->link || f->hangs)) s->env.spare(s->env.user, so_str_of(f->path));
    if (r) {
        so_lock(&s->lock);
        bool look = r == SOTTO_NOT_FOUND && !out && f->depth && s->vanished++ < LOOKS;
        if ((r != SOTTO_NOT_FOUND || (out && f->depth)) && (!s->problem || r == SOTTO_NO_MEMORY)) s->problem = r;
        so_unlock(&s->lock);
        if (look) did_vanish(s, f);
    }
    free_folder(f);
}

// ---- Reading files ----
typedef struct so_open { so_scan *scan; void *file; bool failed; } so_open;
static i64 read_open(void *user, u64 offset, void *buffer, size_t size) {
    so_open *o = user;
    i64 n = o->scan->env.files->read(o->scan->env.files_user, o->file, offset, buffer, size);
    if (n < 0) o->failed = true;
    return n;
}

typedef struct so_read { so_tags tags; char *title, *lyrics; bool film; } so_read;

static so_str name_as_title(so_str path, so_read *r, u32 *number, u32 *disc) {
    so_str name = without_ending(after_slash(path));
    u32 n = 0, digits = 0, value = 0;
    char *t = r->title = so_scan_text(name.at, name.size, &n);
    if (!t) return SO_STR("?");
    if (!memchr(t, ' ', n)) for (u32 i = 0; i < n; i++) if (t[i] == '_') t[i] = ' ';
    n = so_text_clean((so_str){ t, n }, t, n);
    // "1-01 Title", as iTunes names its files.
    u32 d = 0, at = 0;
    while (at < n && at < 2 && digit(t[at])) d = d * 10 + (u32)(t[at++] - '0');
    if (d && (at == 1 || t[0] == '0') && at + 4 < n && t[at] == '-' && digit(t[at + 1]) && digit(t[at + 2]) && (t[at + 3] == ' ' || t[at + 3] == '.') &&
        !(digit(t[at + 4]) || t[at + 4] == '-')) {
        if (!*disc) *disc = d;
        t += at + 1;
        n -= at + 1;
    }
    while (digits < n && digits < 3 && digit(t[digits])) value = value * 10 + (u32)(t[digits++] - '0');
    u32 skip = digits;
    bool sure = value && (t[0] == '0' || value == *number); // "01 Title", but not "99 Luftballons"
    for (; skip < n && (t[skip] == ' ' || t[skip] == '-' || t[skip] == '.'); skip++) if (t[skip] != ' ' && !*number) sure = value != 0; // "12. Title"
    if (!sure || skip == digits || skip == n) skip = 0;
    else *number = value;
    return n > skip ? (so_str){ t + skip, n - skip } : SO_STR("?");
}

static char *load_lyrics(so_scan *s, const char *path, u32 *length) { // NULL: the file could not be read
    u64 size = 0;
    void *file = s->env.files->open(s->env.files_user, path, &size);
    char *out = NULL, *bytes = file && size && size <= LARGEST_TEXT ? so_alloc((size_t)size, 1) : NULL;
    size_t have = 0;
    while (bytes && have < size) {
        i64 n = s->env.files->read(s->env.files_user, file, have, bytes + have, (size_t)size - have);
        if (n <= 0 || (u64)n > size - have) break;
        have += (size_t)n;
    }
    if (have && have == size) out = so_scan_text(bytes, have, length);
    so_free(bytes);
    if (file) s->env.files->close(s->env.files_user, file);
    return out;
}

// true: out is filled and points into r and the batch.
static bool read_file(so_scan *s, const so_batch *b, u32 index, so_read *r, so_track_in *out) {
    const so_scan_file *f = &b->files[index];
    const so_more *more = &b->more[index];
    so_open o = { s, NULL, false };
    u64 size = 0;
    bool young = is_young(more->modified);
    o.file = s->env.files->open(s->env.files_user, f->path.at, &size);
    if (!o.file) { s->env.spare(s->env.user, f->path); return false; }
    if (s->env.files == &so_system_files) so_file_random(o.file);
    i32 problem = so_tags_read(&(so_reader){ &o, read_open, size }, &r->tags);
    s->env.files->close(s->env.files_user, o.file);
    if (problem) { // a file that is not music stops being a track; one that cannot be read now stays
        if (o.failed || young || (problem != SOTTO_BAD_FILE && problem != SOTTO_NOT_SUPPORTED)) s->env.spare(s->env.user, f->path);
        return false;
    }
    if ((r->film = r->tags.video)) return false;
    const so_tags *t = &r->tags;
    const so_str *field = t->field;
    u32 number = t->track;
    u64 inside = t->picture_base64 ? t->picture_size / 4 * 3 : t->picture_size;
    *out = (so_track_in){
        .key = f->path,
        .artist = field[SO_ARTIST],
        .artists = field[SO_ARTISTS],
        .album = field[SO_ALBUM],
        .album_artist = field[SO_ALBUM_ARTIST],
        .genre = field[SO_GENRE],
        .label = field[SO_LABEL],
        .sort_title = field[SO_SORT_TITLE],
        .sort_artist = field[SO_SORT_ARTIST],
        .sort_album = field[SO_SORT_ALBUM],
        .sort_album_artist = field[SO_SORT_ALBUM_ARTIST],
        .mb_track = field[SO_MB_TRACK],
        .mb_album = field[SO_MB_ALBUM],
        .mb_album_artist = field[SO_MB_ALBUM_ARTIST],
        .year = t->year,
        .disc = t->disc,
        .discs = t->discs,
        .length_ms = (u32)SO_MIN(t->length_ms, (u64)UINT32_MAX),
        .compilation = t->compilation,
        .here = true,
        .format = t->format,
        .track_gain = t->track_gain,
        .track_peak = t->track_peak,
        .album_gain = t->album_gain,
        .album_peak = t->album_peak,
        .size = f->size,
        .modified = young ? 0 : f->stamp /* 0: read again next time */,
        .added = b->fresh ? SO_MAX(SO_MIN(more->modified, so_date()), 1) : 0,
        .plays = -1,
        .liked = -1,
    };
    out->title = field[SO_TITLE].size ? field[SO_TITLE] : name_as_title(f->path, r, &number, &out->disc);
    out->number = number;
    // A picture inside the file surely belongs to this album, but a tiny one gives way to a larger one in the folder.
    bool use_inside = inside && (inside >= 16384 || !b->cover.path || b->cover.size <= inside);
    out->cover = use_inside ? SO_STR("in") : so_str_of(b->cover.path);
    // A change of other tags must not look like a new picture. So the picture is known by its place and size: a new one
    // with both the same is taken for the old one.
    u64 place[2] = { t->picture_at, t->picture_size };
    if (use_inside || b->cover.path) out->picture = (u32)(use_inside ? so_hash(place, sizeof place, 3) : b->cover.mark) | 1;
    out->lyrics = field[SO_LYRICS];
    if (more->lyrics && (!out->lyrics.size || lower(more->lyrics[strlen(more->lyrics) - 3]) == 'l')) {
        u32 length = 0;
        if (!(r->lyrics = load_lyrics(s, more->lyrics, &length))) out->modified = 0;
        else if (length) out->lyrics = (so_str){ r->lyrics, length };
    }
    if (young) { so_lock(&s->lock); s->young++; so_unlock(&s->lock); }
    return true;
}

static void read_files(so_scan *s, so_batch *b, u32 from, u32 count) {
    so_read r[CHUNK];
    so_track_in t[CHUNK];
    u32 found = 0, tried = 0, films = 0;
    for (; tried < count && !__atomic_load_n(&s->stop, __ATOMIC_RELAXED); tried++) {
        r[found] = (so_read){ 0 };
        if (read_file(s, b, from + tried, &r[found], &t[found])) { found++; continue; }
        films += r[found].film; // left out, but it is not unreadable
        so_tags_free(&r[found].tags);
    }
    if (found) s->env.tracks(s->env.user, t, found);
    for (u32 i = 0; i < found; i++) { so_tags_free(&r[i].tags); so_free(r[i].title); so_free(r[i].lyrics); }
    so_lock(&s->lock);
    s->done += tried;
    s->unreadable += tried - found - films;
    b->left -= count;
    bool last = !b->left;
    so_unlock(&s->lock);
    if (last) free_batch(b);
}

// ---- Work ----
static int links_by_path(const void *a, const void *b) { return strcmp((*(so_folder *const *)a)->path, (*(so_folder *const *)b)->path); }
// Call with the lock. Sorts the links found so far by path.
static void sort_links(so_scan *s) {
    u32 n = 0, i = 0;
    for (so_folder *f = s->links_next; f; f = f->next) n++;
    so_folder **all = n > 1 ? so_alloc(n, sizeof *all) : NULL; // without memory they stay in the order in which they were found
    s->links = s->links_next;
    s->links_next = NULL;
    if (!all) return;
    for (so_folder *f = s->links; f; f = f->next) all[i++] = f;
    qsort(all, n, sizeof *all, links_by_path);
    for (i = 0; i < n; i++) all[i]->next = i + 1 < n ? all[i + 1] : NULL;
    s->links = all[0];
    so_free(all);
}

static void finish(so_scan *s, bool stopped) {
    u32 again = 0;
    i32 problem = s->problem;
    for (u32 i = 0; i < s->root_count && !stopped; i++) {
        if (s->vanished && !s->roots[i].problem) look_again(s, &s->roots[i]);
        if (!s->roots[i].problem) s->env.folder(s->env.user, so_str_of(s->roots[i].path));
        else if (!problem) problem = s->roots[i].problem;
    }
    if (s->vanished && !stopped) look_at_disks_again(s, NULL);
    if (s->young) again = (YOUNG + 1) * 1000;
    s->env.end(s->env.user, problem, stopped, again);
}

// Waits for a piece of work and does it. false: no work is left.
static bool work(so_scan *s) {
    so_folder *f = NULL;
    so_batch *b = NULL;
    u32 from = 0, count = 0;
    so_lock(&s->lock);
    u32 most_listing = SO_MAX(s->thread_count / 2, 1u);
    while (!s->stop) {
        if (s->folders && (s->listing < most_listing || !s->first)) { f = s->folders; s->folders = f->next; break; }
        if (!s->listing && !s->folders) {
            if (!s->links && s->links_next) sort_links(s);
            if ((f = s->links)) { s->links = f->next; break; }
        }
        if ((b = s->first)) {
            from = b->taken;
            count = SO_MIN(b->count - from, (u32)CHUNK);
            b->taken += count;
            if (b->taken == b->count && !(s->first = b->next)) s->last = NULL;
            break;
        }
        if (!s->active) break;
        so_cond_wait(&s->more, &s->lock, -1);
    }
    if (!f && !b) {
        bool last = !s->active && !s->over, stopped = s->stop;
        if (last) s->over = true;
        so_cond_all(&s->more);
        so_unlock(&s->lock);
        if (last) finish(s, stopped);
        return false;
    }
    s->active++;
    s->listing += f != NULL;
    so_unlock(&s->lock);
    if (f) scan_folder(s, f); else read_files(s, b, from, count);
    so_lock(&s->lock);
    s->active--;
    s->listing -= f != NULL;
    if (s->thread_count > 1) so_cond_all(&s->more);
    so_unlock(&s->lock);
    return true;
}
static void run(void *scan) { while (work(scan)) {} }

// ---- Public functions ----
so_scan *so_scan_new(const so_scan_env *env, const so_scan_root *roots, u32 count, bool thorough) {
    so_scan *s = so_alloc(1, sizeof *s);
    if (!s) return NULL;
    s->env = *env;
    s->thorough = thorough;
    s->links_known = env->files == &so_system_files;
    so_mutex_init(&s->lock);
    so_cond_init(&s->more);
    if (!(s->roots = so_alloc(count, sizeof *s->roots))) goto failed;
    for (const char *at = env->disks, *end; at && (end = strchr(at, '\n')); at = end + 1) if (!add_disk(s, at, (size_t)(end - at), false)) goto failed;
    for (u32 i = count; i--;) {
        size_t n = strlen(roots[i].path);
        while (n > 1 && roots[i].path[n - 1] == '/') n--;
        so_folder *f = so_alloc(1, sizeof *f);
        if (!f) goto failed;
        f->root = i;
        s->root_count = SO_MAX(s->root_count, i + 1);
        if (!(s->roots[i].path = copy(roots[i].path, n)) || !(f->path = copy(roots[i].path, n)) ||
            (s->links_known && (f->real = so_file_real(f->path)) && !(s->roots[i].real = copy(f->real, strlen(f->real))))) { free_folder(f); goto failed; }
        // A root given as a link waits like other links do. Otherwise its files could get one path in this scan and
        // another in the next.
        so_folder **to = f->real && strcmp(f->real, f->path) ? &s->links_next : &s->folders;
        f->next = *to;
        *to = f;
        s->roots[i].fresh = roots[i].fresh;
        s->roots[i].known = roots[i].known;
    }
    return s;
failed:
    so_scan_free(s);
    return NULL;
}

bool so_scan_start(so_scan *s, u32 threads) {
    so_lock(&s->lock); // the new threads wait for this lock until thread_count is right
    for (threads = SO_MIN(SO_MAX(threads, 1u), (u32)SO_LEN(s->threads)); s->thread_count < threads; s->thread_count++)
        if (!so_thread_start(&s->threads[s->thread_count], run, s, "sotto scan", SO_PRIORITY_LOW)) break;
    so_unlock(&s->lock);
    return s->thread_count != 0;
}
bool so_scan_step(so_scan *s) { return work(s); }

void so_scan_stop(so_scan *s) {
    so_lock(&s->lock);
    __atomic_store_n(&s->stop, true, __ATOMIC_RELAXED);
    so_cond_all(&s->more);
    so_unlock(&s->lock);
}

void so_scan_free(so_scan *s) {
    if (!s) return;
    for (u32 i = 0; i < s->thread_count; i++) so_thread_join(&s->threads[i]);
    so_folder *lists[] = { s->folders, s->links, s->links_next };
    for (u32 i = 0; i < SO_LEN(lists); i++) for (so_folder *f; (f = lists[i]);) { lists[i] = f->next; free_folder(f); }
    for (so_batch *b; (b = s->first);) { s->first = b->next; free_batch(b); }
    for (u32 i = 0; i < s->root_count; i++) { so_free(s->roots[i].path); so_free(s->roots[i].real); }
    so_free(s->roots);
    for (u32 i = 0; i < s->disk_count; i++) so_free(s->disks[i].path);
    so_free(s->disks);
    so_free(s->seen);
    so_cond_free(&s->more);
    so_mutex_free(&s->lock);
    so_free(s);
}

void so_scan_counts(so_scan *s, u32 *done, u32 *total, u32 *unreadable) {
    so_lock(&s->lock);
    *done = s->done;
    *total = s->total;
    *unreadable = s->unreadable;
    so_unlock(&s->lock);
}
