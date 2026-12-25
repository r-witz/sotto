// Sequences of calls on the picture cache, compared with a simple model. A picture cache may forget, but must never
// return a wrong or an old picture. As the input decides, the disk fills up, reads and writes fail, files are deleted,
// cut short or damaged, and the program is killed without closing.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define NO_LIMIT (1ll << 40)
static long long disk_left = NO_LIMIT; // bytes until the disk is full
static int fail_in;          // the nth file call from now fails (0: none)
static int fails(void) { return fail_in && !--fail_in; }
static ssize_t test_pwrite(int fd, const void *p, size_t n, off_t at) {
    if (fails()) { errno = EIO; return -1; }
    if (disk_left == NO_LIMIT) return pwrite(fd, p, n, at);
    if (disk_left <= 0) { errno = ENOSPC; return -1; }
    if ((long long)n > disk_left) n = (size_t)disk_left;
    disk_left -= (long long)n;
    return pwrite(fd, p, n, at);
}
static ssize_t test_pread(int fd, void *p, size_t n, off_t at) { if (fails()) { errno = EIO; return -1; } return pread(fd, p, n > 5000 ? n / 2 : n, at); }
static int test_ftruncate(int fd, off_t n) { if (fails()) { errno = EIO; return -1; } return ftruncate(fd, n); }
static int test_rename(const char *a, const char *b) { if (fails()) { errno = EIO; return -1; } return rename(a, b); }
static int stay_in;          // the nth file to be deleted from now stays (0: none)
static int die_in;           // the program is killed instead of deleting the nth file
static int test_unlink(const char *p) { if (die_in && !--die_in) raise(SIGKILL); if (stay_in && !--stay_in) { errno = EACCES; return -1; } return unlink(p); }
#include "../src/base.h"
#define unlink test_unlink
#define pwrite test_pwrite
#define pread test_pread
#define ftruncate test_ftruncate
#define rename test_rename
#include "../src/cache.c"
#undef unlink
#undef pwrite
#undef pread
#undef ftruncate
#undef rename
#include <stdlib.h>

#define KEYS 12u
#define VARIANTS 3u
#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

// The model: the version that was stored last, 0 for none. The bytes and the size of a picture follow from its key,
// variant and version.
static u32 last[KEYS][VARIANTS], versions;
static bool touched;         // files were damaged, so older versions may come back
static bool failed;          // a file call or an allocation may have failed
static char folder[128];

static u32 size_of(u32 k, u32 v, u32 version) { return 1 + (u32)(so_hash(&(u32[3]){ k, v, version }, 12, 1) % (version % 5 ? 3000 : 40000)); }
static void make(u8 *p, u32 k, u32 v, u32 version) {
    u64 s = so_hash(&(u32[3]){ k, v, version }, 12, 2);
    for (u32 i = 0, n = size_of(k, v, version); i < n; i++) {
        if (!(i & 7)) s = s * 6364136223846793005u + 1;
        p[i] = (u8)(s >> (i & 7) * 8);
    }
}

static void check(u32 k, u32 v, const u8 *b, size_t n) {
    static u8 want[40001];
    // The newest first. An older one is right only after damage.
    for (u32 version = last[k][v]; version; version--) {
        if (size_of(k, v, version) == n) { make(want, k, v, version); if (!memcmp(want, b, n)) return; }
        if (!touched) break;
    }
    if (touched)
        for (u32 version = versions; version; version--)
            if (size_of(k, v, version) == n) {
                make(want, k, v, version);
                if (!memcmp(want, b, n)) return;
            }
    MUST(!"a wrong picture");
}

static u32 files_there(void) {
    DIR *d = opendir(folder);
    u32 n = 0;
    for (struct dirent *e; d && (e = readdir(d));) n += e->d_name[0] != '.';
    if (d) closedir(d);
    return n;
}

static void one_file(u32 which, char out[256]) { // one of the pack files, by its place in the folder
    out[0] = 0;
    DIR *d = opendir(folder);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d));) if (e->d_name[0] != '.' && !which--) { snprintf(out, 256, "%.120s/%.120s", folder, e->d_name); break; }
    closedir(d);
}

static void die(so_cache *c) { // as if the program was killed: nothing is written any more
    while (c->pack_count) let_go(c->packs[--c->pack_count]);
    so_free(c->entries);
    so_free(c->folder);
    so_free(c);
}

static void empty_folder(void) {
    DIR *d = opendir(folder);
    if (!d) return;
    char p[512];
    for (struct dirent *e; (e = readdir(d));) if (e->d_name[0] != '.') { snprintf(p, sizeof p, "%s/%s", folder, e->d_name); unlink(p); }
    closedir(d);
    snprintf(p, sizeof p, "%s", folder);
    for (u32 up = 0; up < 3; up++) { rmdir(p); *strrchr(p, '/') = 0; } // so_fuzz_cache_1/deep/er
}

int LLVMFuzzerTestOneInput(const u8 *p, size_t n) {
    static u8 bytes[40001];
    const u8 *end = p + n;
    if (n < 4) return 0;
    if (!folder[0]) snprintf(folder, sizeof folder, "%s/so_fuzz_cache_%d/deep/er", getenv("CACHE_DIR") ? getenv("CACHE_DIR") : "/dev/shm", (int)getpid());
    empty_folder();
    memset(last, 0, sizeof last);
    versions = 0;
    touched = failed = false;
    disk_left = NO_LIMIT;
    fail_in = stay_in = 0;
    so_fail_alloc(0);
    so_cache *c = NULL;
    u64 most = 1000 + (u64)p[0] * 4000;
    p++;
    MUST(!so_cache_open(folder, most, &c));
    while (end - p >= 3) {
        u32 op = p[0] % 32, k = p[1] % KEYS, v = p[2] % VARIANTS, x = p[1] | (u32)p[2] << 8;
        p += 3;
        u8 *b;
        size_t size;
        if (op < 11) {
            u32 version = ++versions, was = last[k][v];
            make(bytes, k, v, version);
            i32 r = so_cache_put(c, k, v, bytes, size_of(k, v, version));
            if (!r) { last[k][v] = version; MUST(c->bytes <= most); }
            else { MUST(r == SOTTO_BAD_ARGUMENT || r == SOTTO_NO_SPACE || r == SOTTO_NOT_ALLOWED || r == SOTTO_NO_MEMORY); last[k][v] = was; }
        } else if (op < 20) {
            if (so_cache_get(c, k, v, &b, &size)) { MUST(last[k][v] || touched); check(k, v, b, size); so_free(b); }
            else MUST(!b && !size);
        } else if (op < 22 && (x >> 8) % 8 == 7) {
            stay_in = x % 4 ? 0 : 1 + x / 4 % 16;
            bool may_fail = stay_in || failed;
            i32 r = so_cache_clear(c);
            MUST(!r || may_fail);
            // Otherwise the remaining files may come back, but only the newest version of each picture.
            if (!r) { MUST(!files_there() && !c->bytes); memset(last, 0, sizeof last); touched = false; }
            for (u32 i = 0; i < KEYS * VARIANTS; i++) MUST(!so_cache_get(c, i / VARIANTS, i % VARIANTS, &b, &size));
        } else if (op < 22) {
            so_cache_forget(c, k);
            memset(last[k], 0, sizeof last[k]);
            for (u32 i = 0; i < VARIANTS; i++) MUST(!so_cache_get(c, k, i, &b, &size));
        } else if (op < 24) {
            char path[4096];
            if (so_cache_path(c, k, v, ".jpg", path, sizeof path)) {
                int fd = open(path, O_RDONLY);
                MUST(fd >= 0);
                ssize_t got = read(fd, bytes, sizeof bytes);
                close(fd);
                MUST(got > 0);
                check(k, v, bytes, (size_t)got);
                char again[4096];
                MUST(so_cache_given(c, k, v, ".jpg", again, sizeof again) && !strcmp(path, again));
            }
        } else if (op < 27) { // closed or killed, and opened again: everything stored must still be there
            bool there[KEYS][VARIANTS];
            bool calm = !touched && !fail_in && c->ready;
            for (u32 i = 0; i < KEYS * VARIANTS && c->ready; i++) there[i / VARIANTS][i % VARIANTS] = find(c, i / VARIANTS, i % VARIANTS) != NULL;
            if (op == 24) so_cache_close(c); else die(c);
            so_fail_alloc(0);
            MUST(!so_cache_open(folder, op == 26 ? most : (most = 1000 + (u64)(x & 255) * 4000), &c));
            if (calm) for (u32 i = 0; i < KEYS * VARIANTS; i++) {
                bool now = so_cache_get(c, i / VARIANTS, i % VARIANTS, &b, &size);
                if (now) { check(i / VARIANTS, i % VARIANTS, b, size); so_free(b); }
                MUST(now || !there[i / VARIANTS][i % VARIANTS]);
                MUST(!now || failed || there[i / VARIANTS][i % VARIANTS]); // a picture that could not be read once may be readable again
            }
        } else if (op == 27) disk_left = x % 3 ? x * 2 : NO_LIMIT;
        else if (op == 28) { fail_in = x % 64; failed = true; }
        else if (op == 29) { so_fail_alloc(x % 32); failed = true; }
        else { // somebody else changes the folder
            char path[256];
            one_file(p[-2] % 4, path);
            if (!path[0]) continue;
            touched = true;
            struct stat s;
            int fd = open(path, O_RDWR);
            if (fd < 0 || fstat(fd, &s)) { if (fd >= 0) close(fd); continue; }
            if (op == 30) { if (x & 256) unlink(path); else MUST(!ftruncate(fd, (off_t)(s.st_size * (x >> 9) / 128)));
            } else
                for (u32 i = 0; i < 8; i++) {
                    u8 junk = (u8)(x >> i);
                    MUST(pwrite(fd, &junk, 1, (off_t)(so_hash(&(u32[2]){ x, i }, 8, 3) % (u64)(s.st_size + 1))) == 1);
                }
            close(fd);
        }
    }
    so_fail_alloc(0);
    so_cache_close(c);
    return 0;
}
