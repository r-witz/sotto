// The picture cache: a few large files instead of thousands of small ones, which are slow to list, open and delete on phones.
//
// Pictures are added to the end of the newest file (such as 00000012.pack). When all files together get too large, the
// oldest one is deleted. Those of its pictures that have been read since they were added are first copied to the newest
// file. So reading never writes, and pictures in use stay.
//
// A full file ends with a list of what is in it, so that only this list has to be read when the cache is opened. After
// a crash the newest file has no list, and its pictures are found one by one.
//
// Every picture has a hash, which is checked when the picture is read. Whatever happens to the files, a wrong picture
// is never given out, only none.
#include "image.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#if !defined(EDQUOT)
#define EDQUOT ENOSPC
#endif

#define MARK 0x31636f73u      // "soc1": in front of every picture
#define LIST_MARK 0x316c6f73u // "sol1": in the tail, after a list
#define FORGET UINT32_MAX     // as a size: all earlier pictures of this key are gone
#define FILES 32u             // the cache is divided into about this many files
#define EXPORTS 16u           // pictures given out as files of their own

// In front of every picture. hash is that of the picture, check that of the head itself.
typedef struct head { u32 mark, variant; u64 key, hash; u32 size, check; } head;
// The end of a full file. After the pictures, from byte `end` on, come GAP zeros, which mark their end, then `count`
// heads, and then this.
typedef struct tail { u32 mark, count; u64 hash, end; } tail;
#define GAP 8u

typedef struct pack {
    i32 fd;
    u32 number;       // the name of the file
    u32 end;          // bytes used by pictures, without the list
    u32 users;        // reads in progress, plus one while the file is part of the cache
    // The heads of its pictures, for the list at its end. Only the newest file has them in memory.
    head *list;
    u32 count, room;
} pack;

// A place in the table. size 0: free. at: where the head is in the file. pack: the number of the file. used: read since it was added.
typedef struct entry { u64 key; u32 variant, size, at; u32 used : 1, pack : 31; } entry;

struct so_cache {
    so_mutex lock;    // guards everything below; held only for a moment
    so_mutex writing; // for one change at a time; taken before lock, and held while files are written
    char *folder;
    u64 most, bytes;
    pack *packs[FILES * 2 + 2]; // oldest first
    u32 pack_count;
    entry *entries;
    u32 count, mask;  // the table has mask + 1 places
    u32 number;       // the highest that a file ever had
    bool ready;       // the files have been read
    bool unsure;      // something could not be read: the files may hold more than entries says
    // Something, or everything, was to be forgotten before the files could be read: all files have to go.
    bool empty_first;
    u32 clears;       // how often everything was deleted
    // Changed only with both locks held. old: the cache may have another picture by now.
    struct { u64 key; u32 variant; bool old; char end[8]; } exports[EXPORTS];
    u32 export_next, forgets;
};

// ---- Files ----
static bool path_of(const so_cache *c, char *out, size_t room, const char *name) {
    i32 n = snprintf(out, room, "%s/%s", c->folder, name);
    return n > 0 && (size_t)n < room;
}
static bool pack_path(const so_cache *c, u32 number, char out[4096]) {
    char name[24];
    snprintf(name, sizeof name, "%08x.pack", number);
    return path_of(c, out, 4096, name);
}

#if defined(_WIN32)
static wchar_t *wide(const char *path, wchar_t out[4096]) { return MultiByteToWideChar(CP_UTF8, 0, path, -1, out, 4096) ? out : NULL; }
static i32 file_open(const char *path, bool create) {
    wchar_t w[4096];
    HANDLE h = wide(path, w) ? CreateFileW(w, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                   create ? CREATE_NEW : OPEN_EXISTING, 0, NULL)
                             : INVALID_HANDLE_VALUE;
    if (h == INVALID_HANDLE_VALUE) errno = GetLastError() == ERROR_FILE_EXISTS ? EEXIST : GetLastError() == ERROR_DISK_FULL ? ENOSPC : ENOENT;
    return h == INVALID_HANDLE_VALUE ? -1 : _open_osfhandle((intptr_t)h, _O_BINARY | _O_RDWR);
}
static i64 file_at(i32 fd, void *p, size_t size, u64 at, bool write) {
    OVERLAPPED o = { .Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32) };
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    DWORD done = 0;
    BOOL ok = write ? WriteFile(h, p, (DWORD)size, &done, &o) : ReadFile(h, p, (DWORD)size, &done, &o);
    if (!ok && !done) errno = GetLastError() == ERROR_DISK_FULL ? ENOSPC : EIO;
    return ok || done ? (i64)done : -1;
}
static bool file_cut(i32 fd, u64 size) { return !_chsize_s(fd, (i64)size); }
static void file_close(i32 fd) { _close(fd); }
static bool file_delete(const char *path) { wchar_t w[4096]; return wide(path, w) && (DeleteFileW(w) || GetLastError() == ERROR_FILE_NOT_FOUND); }
static bool file_move(const char *from, const char *to) {
    wchar_t a[4096], b[4096];
    return wide(from, a) && wide(to, b) && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
}
static void folder_make(const char *path) { wchar_t w[4096]; if (wide(path, w)) CreateDirectoryW(w, NULL); }
static u64 file_size(i32 fd) { i64 n = _filelengthi64(fd); return n > 0 ? (u64)n : 0; }
static bool file_gone(i32 fd) { BY_HANDLE_FILE_INFORMATION i; return !GetFileInformationByHandle((HANDLE)_get_osfhandle(fd), &i) || !i.nNumberOfLinks; }
static bool folder_list(const char *folder, void (*each)(void *, const char *), void *user) {
    char pattern[4096], name[1024];
    wchar_t w[4096];
    WIN32_FIND_DATAW f;
    if (snprintf(pattern, sizeof pattern, "%s/*", folder) >= (i32)sizeof pattern || !wide(pattern, w)) return false;
    HANDLE h = FindFirstFileW(w, &f);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    do { if (WideCharToMultiByte(CP_UTF8, 0, f.cFileName, -1, name, sizeof name, NULL, NULL)) each(user, name); } while (FindNextFileW(h, &f));
    bool all = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(h);
    return all;
}
#else
#if !defined(O_CLOEXEC)
#define O_CLOEXEC 0
#endif
static i32 file_open(const char *path, bool create) { return open(path, O_RDWR | O_CLOEXEC | (create ? O_CREAT | O_EXCL : 0), 0600); }
static i64 file_at(i32 fd, void *p, size_t size, u64 at, bool write) { return write ? pwrite(fd, p, size, (off_t)at) : pread(fd, p, size, (off_t)at); }
static bool file_cut(i32 fd, u64 size) { return !ftruncate(fd, (off_t)size); }
static void file_close(i32 fd) { close(fd); }
static bool file_delete(const char *path) { return !unlink(path) || errno == ENOENT; }
static bool file_move(const char *from, const char *to) { return !rename(from, to); }
static void folder_make(const char *path) { mkdir(path, 0700); }
static u64 file_size(i32 fd) { struct stat s; return !fstat(fd, &s) && s.st_size > 0 ? (u64)s.st_size : 0; }
static bool file_gone(i32 fd) { struct stat s; return fstat(fd, &s) || !s.st_nlink; }
static bool folder_list(const char *folder, void (*each)(void *, const char *), void *user) {
    DIR *d = opendir(folder);
    if (!d) return errno == ENOENT;
    for (struct dirent *e; errno = 0, (e = readdir(d));) each(user, e->d_name);
    bool all = !errno;
    closedir(d);
    return all;
}
#endif

static bool file_all(i32 fd, void *p, size_t size, u64 at, bool write) {
    for (u8 *b = p; size;) {
        i64 n = file_at(fd, b, SO_MIN(size, (size_t)1 << 30), at, write);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        b += n; at += (u64)n; size -= (size_t)n;
    }
    return true;
}

// Creates the folder and those above it.
static void folder_make_all(const char *path) {
    char p[4096];
    size_t n = strlen(path);
    if (n >= sizeof p) return;
    memcpy(p, path, n + 1);
    for (size_t i = 1; i < n; i++) if (p[i] == '/' || p[i] == '\\') { char was = p[i]; p[i] = 0; folder_make(p); p[i] = was; }
    folder_make(p);
}

// ---- The table of pictures ----
static u32 place_of(const so_cache *c, u64 key, u32 variant) { return (u32)so_hash(&(u64[2]){ key, variant }, 16, 0) & c->mask; }

static entry *find(so_cache *c, u64 key, u32 variant) {
    if (!c->count) return NULL;
    for (u32 i = place_of(c, key, variant); c->entries[i].size; i = (i + 1) & c->mask)
        if (c->entries[i].key == key && c->entries[i].variant == variant) return &c->entries[i];
    return NULL;
}

// Makes room for one more entry. This is called before a file is written, because nothing may fail after that.
static bool place_free(so_cache *c) {
    if (c->entries && (u64)c->count * 4 < (u64)c->mask * 3) return true;
    u32 before = c->entries ? c->mask + 1 : 0, room = before ? before * 2 : 256;
    entry *was = c->entries, *more = room ? so_alloc(room, sizeof *more) : NULL;
    if (!more) return false;
    c->entries = more;
    c->mask = room - 1;
    for (u32 i = 0; i < before; i++) if (was[i].size) {
        u32 k = place_of(c, was[i].key, was[i].variant);
        while (more[k].size) k = (k + 1) & c->mask;
        more[k] = was[i];
    }
    so_free(was);
    return true;
}

static void add(so_cache *c, entry e) { // place_free has returned true
    u32 i = place_of(c, e.key, e.variant);
    while (c->entries[i].size && (c->entries[i].key != e.key || c->entries[i].variant != e.variant)) i = (i + 1) & c->mask;
    c->count += !c->entries[i].size;
    c->entries[i] = e;
}

static void take_out(so_cache *c, entry *e) {
    u32 hole = (u32)(e - c->entries);
    // Later entries that belong before the hole move up into it.
    for (u32 i = (hole + 1) & c->mask; c->entries[i].size; i = (i + 1) & c->mask) {
        u32 home = place_of(c, c->entries[i].key, c->entries[i].variant);
        if (((i - home) & c->mask) < ((i - hole) & c->mask)) continue;
        c->entries[hole] = c->entries[i];
        hole = i;
    }
    c->entries[hole] = (entry){ 0 };
    c->count--;
}

// Removes all entries of a key, or of a file when number is not 0. Returns the number of the newest file they were in.
static u32 take_out_all(so_cache *c, u64 key, u32 number) {
    u32 newest = 0;
    for (u32 i = 0; c->count && i <= c->mask;) {
        entry *e = &c->entries[i];
        if (!e->size || (number ? e->pack != number : e->key != key)) { i++; continue; }
        newest = SO_MAX(newest, (u32)e->pack);
        take_out(c, e); // another entry may have moved here: look again
    }
    return newest;
}

// ---- The files of the cache ----
static u32 check_of(const head *h) { return (u32)so_hash(h, offsetof(head, check), MARK); }
static bool good(const head *h) { return h->mark == MARK && h->check == check_of(h) && h->size; }
// The bytes that a picture and its head take in a file
static u64 whole(u32 size) { return sizeof(head) + (size == FORGET ? 0 : ((u64)size + 7) & ~(u64)7); }
static u64 pack_most(const so_cache *c) { return SO_MIN(SO_MAX(c->most / FILES, (u64)1 << 16), (u64)1 << 30); }

static void let_go(pack *p) { // with lock held
    if (--p->users) return;
    file_close(p->fd);
    so_free(p->list);
    so_free(p);
}

static bool pack_add(so_cache *c, pack *p) {
    if (c->pack_count == SO_LEN(c->packs)) return false;
    c->packs[c->pack_count++] = p;
    c->bytes += p->end;
    return true;
}

static pack *pack_new(so_cache *c) {
    char path[4096];
    pack *p = so_alloc(1, sizeof *p);
    if (!p) return NULL;
    *p = (pack){ .number = c->number + 1, .users = 1 };
    for (u32 i = 0; i < 2; i++) { // a second try, after deleting a file in the way or creating the folder
        p->fd = pack_path(c, p->number, path) ? file_open(path, true) : -1;
        if (p->fd >= 0) break;
        if (errno == EEXIST) { file_delete(path); continue; }
        folder_make_all(c->folder);
    }
    if (p->fd < 0) { so_free(p); return NULL; }
    so_lock(&c->lock);
    c->number = p->number;
    so_unlock(&c->lock);
    return p;
}

// Reads what is in a file: from its list or, when that is missing, picture by picture. Damage ends it: what comes after is not used.
// Returns false when the file could not be read now. That is not damage: the file stays as it is, and nothing is added to it.
static bool pack_read(pack *p) {
    u64 size = SO_MIN(file_size(p->fd), (u64)UINT32_MAX), at = 0;
    tail t;
    if (size > sizeof t) {
        if (!file_all(p->fd, &t, sizeof t, size - sizeof t, false)) goto failed;
        if (t.mark == LIST_MARK && t.end < size && t.end + GAP + (u64)t.count * sizeof(head) + sizeof t == size) {
            if (!so_reserve(&p->list, &p->room, t.count) || !file_all(p->fd, p->list, t.count * sizeof(head), t.end + GAP, false)) goto failed;
            if (so_hash(p->list, t.count * sizeof(head), t.end) == t.hash) {
                for (; p->count < t.count && good(&p->list[p->count]) && at + whole(p->list[p->count].size) <= t.end; p->count++)
                    at += whole(p->list[p->count].size);
                p->end = (u32)at;
                return true;
            }
        }
    }
    for (head h; at + sizeof h <= size; at += whole(h.size)) {
        if (!file_all(p->fd, &h, sizeof h, at, false)) goto failed;
        if (!good(&h) || at + whole(h.size) > size) break;
        if (!so_reserve(&p->list, &p->room, (u64)p->count + 1)) goto failed;
        p->list[p->count++] = h;
    }
    p->end = (u32)at;
    return true;
failed:
    p->count = 0;
    p->end = (u32)size;
    return false;
}

// Writes the list at the end of a file that gets no more pictures for now. The list only saves time: when it cannot be
// written, nothing is lost.
static void pack_finish(pack *p) {
    tail t = { LIST_MARK, p->count, so_hash(p->list, p->count * sizeof(head), p->end), p->end };
    u64 size = p->count * sizeof(head), at = (u64)p->end + GAP;
    if (size && file_cut(p->fd, p->end) && file_cut(p->fd, at) && file_all(p->fd, p->list, size, at, true)) file_all(p->fd, &t, sizeof t, at + size, true);
}

static void delete_oldest(so_cache *c) { // with lock held
    char path[4096];
    pack *p = c->packs[0];
    take_out_all(c, 0, p->number);
    // A file that cannot be deleted is emptied, or it would give out old pictures one day.
    if (!file_gone(p->fd) && !(pack_path(c, p->number, path) && file_delete(path))) file_cut(p->fd, 0);
    c->bytes -= p->end;
    memmove(c->packs, c->packs + 1, --c->pack_count * sizeof *c->packs);
    let_go(p);
}

typedef struct names { so_cache *c; u32 *number; u32 count, room; bool failed; } names;
// Called for each name in the folder: notes the numbers of the .pack files, and deletes the files made by so_cache_path.
static void see_name(void *user, const char *name) {
    names *n = user;
    u32 number = 0, i = 0;
    for (; i < 8; i++) {
        char ch = name[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return;
        number = number << 4 | (u32)(ch <= '9' ? ch - '0' : ch - 'a' + 10);
    }
    if (!strcmp(name + 8, ".pack") && number && number < 1u << 30) {
        if (so_reserve(&n->number, &n->room, (u64)n->count + 1)) n->number[n->count++] = number;
        else n->failed = true;
        return;
    }
    char path[4096];
    for (; i < 16; i++) if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f'))) return;
    if (name[16] == '-' && path_of(n->c, path, sizeof path, name) && !file_delete(path) && n->c->empty_first) n->failed = true;
}

static bool list_files(so_cache *c, names *n) { // sorted, the oldest first
    bool all = folder_list(c->folder, see_name, n) && !n->failed;
    for (u32 i = 1; i < n->count; i++)
        for (u32 k = i; k && n->number[k - 1] > n->number[k]; k--) {
            u32 t = n->number[k];
            n->number[k] = n->number[k - 1];
            n->number[k - 1] = t;
        }
    return all;
}

// Deletes the oldest file first and stops at the first one that cannot be deleted. What is left is always the newest,
// so that no old picture comes back.
static bool delete_files(const so_cache *c, const names *n) {
    char path[4096];
    for (u32 i = 0; i < n->count; i++) if (!pack_path(c, n->number[i], path) || !file_delete(path)) return false;
    return true;
}

// Called when a file could not be read. What is known from older files may be out of date, and no picture is better
// than an old one. The next start may be able to read everything.
static void know_nothing(so_cache *c) {
    if (c->entries) memset(c->entries, 0, ((size_t)c->mask + 1) * sizeof *c->entries);
    c->count = 0;
    c->unsure = true;
}

// Opens the files and enters their pictures in the table.
static bool take_in(so_cache *c, const names *n) {
    for (u32 i = 0; i < n->count; i++) {
        char path[4096];
        if (!pack_path(c, n->number[i], path)) return false;
        if (n->count - i > SO_LEN(c->packs) - 2) { file_delete(path); continue; }
        pack *p = so_alloc(1, sizeof *p);
        if (!p) return false;
        *p = (pack){ .fd = file_open(path, false), .number = n->number[i], .users = 1 };
        if (p->fd < 0) { so_free(p); if (errno == ENOENT) continue; return false; }
        if (!pack_read(p)) know_nothing(c);
        else if (!p->count) { file_delete(path); let_go(p); continue; }
        pack_add(c, p);
        u32 at = 0;
        for (u32 k = 0; k < p->count; at += (u32)whole(p->list[k].size), k++) {
            const head *h = &p->list[k];
            if (h->size == FORGET) { take_out_all(c, h->key, 0); continue; }
            if (!place_free(c)) return false;
            add(c, (entry){ .key = h->key, .variant = h->variant, .size = h->size, .at = at, .pack = p->number & 0x7fffffff });
        }
        // Only the newest file needs its list in memory. The others have it on disk.
        if (i + 1 < n->count) { so_free(p->list); p->list = NULL; p->count = p->room = 0; }
    }
    return true;
}

// Called on first use: finds the files and what is in them. It is all or nothing: a file that is there but not known
// here would outlive newer ones, and give out old pictures one day. When this fails, the next call tries again.
static void get_ready(so_cache *c) { // called with writing and lock held
    names n = { .c = c };
    if (c->ready) return;
    c->ready = list_files(c, &n);
    if (n.count) c->number = SO_MAX(c->number, n.number[n.count - 1]);
    c->ready = c->ready && (c->empty_first ? delete_files(c, &n) : take_in(c, &n));
    so_free(n.number);
    if (c->ready) { c->empty_first = false; return; }
    while (c->pack_count) let_go(c->packs[--c->pack_count]);
    c->bytes = 0;
    know_nothing(c);
}

static pack *pack_of(const so_cache *c, u32 number) {
    for (u32 i = c->pack_count; i--;) if (c->packs[i]->number == number) return c->packs[i];
    return NULL;
}

// ---- Adding ----
// Adds a picture to the newest file, or to a new one when that is full. only_mark: adds only a note that the pictures
// of this key are gone. Called with writing held, but not lock.
static i32 append(so_cache *c, u64 key, u32 variant, const void *bytes, u32 size, bool only_mark) {
    static const u8 zeros[8];
    head h = { .mark = MARK, .variant = variant, .key = key, .size = only_mark ? FORGET : size };
    u64 need = whole(h.size);
    h.hash = only_mark ? 0 : so_hash(bytes, size, key);
    h.check = check_of(&h);
    pack *p = c->pack_count ? c->packs[c->pack_count - 1] : NULL;
    // Someone emptied the folder. Files that are deleted but still open cannot be found again after a restart, so let go of them.
    if (p && file_gone(p->fd)) {
        so_lock(&c->lock);
        while (c->pack_count && file_gone(c->packs[0]->fd)) delete_oldest(c);
        while (c->pack_count && file_gone(c->packs[c->pack_count - 1]->fd)) {
            p = c->packs[--c->pack_count];
            take_out_all(c, 0, p->number);
            c->bytes -= p->end;
            let_go(p);
        }
        so_unlock(&c->lock);
        p = c->pack_count ? c->packs[c->pack_count - 1] : NULL;
    }
    // A file with no list in memory was already full, or could not be read.
    if (!p || (p->end && (!p->count || p->end + need > pack_most(c)))) {
        if (p) { pack_finish(p); so_free(p->list); p->list = NULL; p->count = p->room = 0; }
        if (!(p = pack_new(c))) return errno == ENOSPC ? SOTTO_NO_SPACE : SOTTO_NOT_ALLOWED;
        so_lock(&c->lock);
        bool ok = pack_add(c, p);
        if (!ok) let_go(p);
        so_unlock(&c->lock);
        if (!ok) return SOTTO_NO_SPACE;
    }
    so_lock(&c->lock);
    bool room = place_free(c);
    so_unlock(&c->lock);
    if (!room || !so_reserve(&p->list, &p->room, (u64)p->count + 1)) return SOTTO_NO_MEMORY;
    // After the pictures there may be the old list, or what a full disk left.
    if (file_size(p->fd) != p->end && !file_cut(p->fd, p->end)) return SOTTO_NOT_ALLOWED;
    u64 at = p->end;
    if (!file_all(p->fd, &h, sizeof h, at, true) || (!only_mark && (!file_all(p->fd, (void *)(uintptr_t)bytes, size, at + sizeof h, true) ||
        !file_all(p->fd, (void *)(uintptr_t)zeros, (size_t)(need - sizeof h - size), at + sizeof h + size, true)))) {
        i32 r = errno == ENOSPC || errno == EDQUOT ? SOTTO_NO_SPACE : SOTTO_NOT_ALLOWED;
        file_cut(p->fd, at);
        return r;
    }
    p->list[p->count++] = h;
    so_lock(&c->lock);
    p->end += (u32)need;
    c->bytes += need;
    if (!only_mark) add(c, (entry){ .key = key, .variant = variant, .size = size, .at = (u32)at, .pack = p->number & 0x7fffffff });
    so_unlock(&c->lock);
    return SOTTO_OK;
}

static u8 *read_entry(const pack *p, const entry *e) {
    head h;
    u8 *b = so_resize(NULL, e->size, 1);
    if (b && file_all(p->fd, &h, sizeof h, e->at, false) && good(&h) && h.key == e->key && h.variant == e->variant && h.size == e->size &&
        file_all(p->fd, b, e->size, e->at + sizeof h, false) && so_hash(b, e->size, e->key) == h.hash) return b;
    so_free(b);
    return NULL;
}

// Deletes the oldest files until `need` more bytes fit. Pictures that were read since they were added are added again,
// but no more than half of the file, so that this comes to an end.
static void make_room(so_cache *c, u64 need) {
    while (c->pack_count && (c->bytes + need > c->most || c->pack_count > SO_LEN(c->packs) - 2)) {
        pack *p = c->packs[0];
        entry *keep = NULL;
        u32 count = 0, room = 0;
        u64 bytes = 0;
        so_lock(&c->lock);
        p->users++; // append may let go of the file if someone deleted it
        for (u32 i = 0; c->pack_count > 1 && c->count && i <= c->mask; i++) {
            const entry *e = &c->entries[i];
            if (!e->size || !e->used || e->pack != p->number || bytes + whole(e->size) > p->end / 2 || !so_reserve(&keep, &room, (u64)count + 1)) continue;
            keep[count++] = *e;
            bytes += whole(e->size);
        }
        so_unlock(&c->lock);
        for (u32 i = 0; i < count; i++) {
            u8 *b = read_entry(p, &keep[i]);
            if (b && append(c, keep[i].key, keep[i].variant, b, keep[i].size, false)) i = count; // the disk is full: only delete
            so_free(b);
        }
        so_free(keep);
        so_lock(&c->lock);
        if (c->pack_count && c->packs[0] == p) delete_oldest(c);
        let_go(p);
        so_unlock(&c->lock);
    }
}

// ---- Public functions (image.h) ----
i32 so_cache_open(const char *folder, u64 most, so_cache **out) {
    *out = NULL;
    size_t n = folder ? strlen(folder) : 0;
    if (!n || n > 4000) return SOTTO_BAD_ARGUMENT;
    so_cache *c = so_alloc(1, sizeof *c);
    if (!c || !(c->folder = so_resize(NULL, n + 1, 1))) { so_free(c); return SOTTO_NO_MEMORY; }
    memcpy(c->folder, folder, n + 1);
    c->most = most;
    so_mutex_init(&c->lock);
    so_mutex_init(&c->writing);
    *out = c;
    return SOTTO_OK;
}

void so_cache_close(so_cache *c) {
    if (!c) return;
    if (c->pack_count) pack_finish(c->packs[c->pack_count - 1]);
    while (c->pack_count) let_go(c->packs[--c->pack_count]);
    so_mutex_free(&c->lock);
    so_mutex_free(&c->writing);
    so_free(c->entries);
    so_free(c->folder);
    so_free(c);
}

// Returns with lock held. If c->ready is still false, there is nothing in the cache, and nothing may be added.
static void start(so_cache *c) {
    so_lock(&c->lock);
    if (c->ready) return;
    so_unlock(&c->lock);
    so_lock(&c->writing); // the order in which the two are taken everywhere
    so_lock(&c->lock);
    get_ready(c);
    so_unlock(&c->writing);
}

// Takes writing. Returns false, without holding it, when everything was deleted since `clears` was read: work that
// began before that must leave nothing behind.
static bool start_writing(so_cache *c, u32 clears) {
    so_lock(&c->writing);
    so_lock(&c->lock);
    bool same = c->clears == clears;
    so_unlock(&c->lock);
    if (!same) so_unlock(&c->writing);
    return same;
}

// The index of this export, or EXPORTS when there is none.
static u32 find_export(const so_cache *c, u64 key, u32 variant, const char *end) {
    u32 i = 0;
    while (i < EXPORTS && !(c->exports[i].end[0] && c->exports[i].key == key && c->exports[i].variant == variant && !strcmp(c->exports[i].end, end))) i++;
    return i;
}
// Called with lock held when a key gets another picture or none: files already given out are out of date.
static void outdate(so_cache *c, u64 key) {
    c->forgets++;
    for (u32 i = 0; i < EXPORTS; i++) c->exports[i].old |= c->exports[i].key == key;
}

// The same as so_cache_get. clears: how often everything had been deleted when the read began.
static bool get(so_cache *c, u64 key, u32 variant, u8 **out, size_t *size, u32 *clears) {
    *out = NULL;
    *size = 0;
    start(c);
    *clears = c->clears;
    entry *there = find(c, key, variant), e = there ? *there : (entry){ 0 };
    pack *p = there ? pack_of(c, e.pack) : NULL;
    if (p) { there->used = 1; p->users++; }
    so_unlock(&c->lock);
    if (!p) return false;
    u8 *b = read_entry(p, &e);
    so_lock(&c->lock);
    there = b ? NULL : find(c, key, variant);
    if (!b) c->unsure = true;
    // The picture is damaged, or was cut off by someone else.
    if (there && there->pack == e.pack && there->at == e.at) take_out(c, there);
    let_go(p);
    if (c->clears != *clears) { so_free(b); b = NULL; }
    so_unlock(&c->lock);
    *out = b;
    *size = b ? e.size : 0;
    return b != NULL;
}
bool so_cache_get(so_cache *c, u64 key, u32 variant, u8 **out, size_t *size) { u32 clears; return get(c, key, variant, out, size, &clears); }
u32 so_cache_above(so_cache *c, u64 key, u32 variant, u32 most) { // looks at all entries, so it is only for rare cases
    u32 best = 0;
    start(c);
    for (u32 i = 0; c->count && i <= c->mask; i++) {
        const entry *e = &c->entries[i];
        if (e->size && e->key == key && e->variant > variant && e->variant <= (best ? best : most)) best = e->variant;
    }
    so_unlock(&c->lock);
    return best;
}

i32 so_cache_put(so_cache *c, u64 key, u32 variant, const void *bytes, size_t size) {
    if (!size || size > SO_MIN(pack_most(c) * 4, (u64)1 << 30) || whole((u32)size) > c->most) return SOTTO_BAD_ARGUMENT;
    start(c);
    bool ready = c->ready;
    u32 clears = c->clears;
    if (find(c, key, variant)) outdate(c, key);
    so_unlock(&c->lock);
    if (!ready) return SOTTO_NOT_ALLOWED;
    if (!start_writing(c, clears)) return SOTTO_OK; // as if it had been added and then deleted
    make_room(c, whole((u32)size));
    i32 r = append(c, key, variant, bytes, (u32)size, false);
    if (r == SOTTO_NO_SPACE && c->pack_count > 1) { // others filled the disk: make do with less
        so_lock(&c->lock);
        delete_oldest(c);
        so_unlock(&c->lock);
        r = append(c, key, variant, bytes, (u32)size, false);
    }
    so_unlock(&c->writing);
    return r;
}

void so_cache_forget(so_cache *c, u64 key) {
    start(c);
    u32 number = take_out_all(c, key, 0), clears = c->clears;
    outdate(c, key);
    if (c->unsure) number = c->number;
    if (!c->ready) { c->empty_first = true; number = 0; }
    so_unlock(&c->lock);
    if (!number || !start_writing(c, clears)) return;
    make_room(c, sizeof(head));
    bool noted = !append(c, key, 0, NULL, 0, true); // without this note they would be back after a restart
    so_lock(&c->lock);
    while (!noted && c->pack_count && c->packs[0]->number <= number) delete_oldest(c);
    so_unlock(&c->lock);
    so_unlock(&c->writing);
}

i32 so_cache_clear(so_cache *c) {
    names n = { .c = c };
    so_lock(&c->writing);
    so_lock(&c->lock);
    c->clears++;
    while (c->pack_count) let_go(c->packs[--c->pack_count]);
    so_free(c->entries);
    c->entries = NULL;
    c->count = c->mask = 0;
    c->bytes = 0;
    memset(c->exports, 0, sizeof c->exports);
    c->unsure = false;
    // From here on other threads find nothing, and need not wait for the files.
    c->ready = c->empty_first = true;
    so_unlock(&c->lock);
    bool all = list_files(c, &n) && delete_files(c, &n);
    so_lock(&c->lock);
    if (n.count) c->number = SO_MAX(c->number, n.number[n.count - 1]);
    c->ready = all; // if not, the next call tries again
    c->empty_first = !all;
    so_unlock(&c->lock);
    so_unlock(&c->writing);
    so_free(n.number);
    return all ? SOTTO_OK : SOTTO_NOT_ALLOWED;
}

bool so_cache_given(so_cache *c, u64 key, u32 variant, const char *end, char *out, size_t room) {
    char name[64];
    if (snprintf(name, sizeof name, "%016llx-%u%s", (unsigned long long)key, variant, end) < 0 || !path_of(c, out, room, name)) return false;
    so_lock(&c->lock);
    u32 i = find_export(c, key, variant, end);
    bool there = i < EXPORTS && !c->exports[i].old;
    so_unlock(&c->lock);
    i32 fd = there ? file_open(out, false) : -1;
    if (fd >= 0) file_close(fd);
    return fd >= 0;
}
bool so_cache_path(so_cache *c, u64 key, u32 variant, const char *end, char *out, size_t room) {
    char name[64], old[64], path[4096], part[4096];
    u8 *b;
    size_t size;
    u32 clears;
    so_lock(&c->lock);
    u32 forgets = c->forgets;
    so_unlock(&c->lock);
    if (!end[0] || strlen(end) >= sizeof c->exports->end || snprintf(name, sizeof name, "%016llx-%u%s", (unsigned long long)key, variant, end) < 0)
        return false;
    if (!path_of(c, out, room, name) || !path_of(c, path, sizeof path, name) || !path_of(c, part, sizeof part, "0000000000000000-part")) return false;
    if (!get(c, key, variant, &b, &size, &clears)) return false;
    if (!start_writing(c, clears)) { so_free(b); return false; }
    u32 i = find_export(c, key, variant, end);
    i32 fd = i < EXPORTS ? file_open(path, false) : -1;
    u8 *was = fd >= 0 && file_size(fd) == size ? so_resize(NULL, size, 1) : NULL;
    // The file is still there from the last time.
    bool ok = was && file_all(fd, was, size, 0, false) && !memcmp(was, b, size);
    so_free(was);
    if (fd >= 0) file_close(fd);
    if (!ok) {
        file_delete(part);
        fd = file_open(part, true);
        ok = fd >= 0 && file_all(fd, b, size, 0, true);
        if (fd >= 0) file_close(fd);
        ok = ok && file_move(part, path);
        if (!ok) file_delete(part);
        if (ok && i == EXPORTS) {
            i = c->export_next++ % EXPORTS;
            so_lock(&c->lock);
            bool full = c->exports[i].end[0];
            c->exports[i].old = true;
            so_unlock(&c->lock);
            if (full && snprintf(old, sizeof old, "%016llx-%u%s", (unsigned long long)c->exports[i].key, c->exports[i].variant, c->exports[i].end) > 0 &&
                path_of(c, path, sizeof path, old)) file_delete(path);
            so_lock(&c->lock);
            c->exports[i].key = key;
            c->exports[i].variant = variant;
            memcpy(c->exports[i].end, end, strlen(end) + 1);
            so_unlock(&c->lock);
        }
    }
    so_lock(&c->lock);
    if (i < EXPORTS) c->exports[i].old = !ok || c->forgets != forgets;
    so_unlock(&c->lock);
    so_unlock(&c->writing);
    so_free(b);
    return ok;
}
