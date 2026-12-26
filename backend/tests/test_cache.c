// Tests the picture cache: inputs from the fuzzer, random calls, threads, a program that is killed while it writes, and
// what is removed when the cache is full.
#include "test.h"
#include "../src/base.h"
#include <unistd.h>
static __thread so_mutex *wait_at; // this thread waits before it locks this mutex, until stage is 2
static u32 stage;
static void test_lock(so_mutex *m) {
    if (m == wait_at) for (__atomic_store_n(&stage, 1, __ATOMIC_SEQ_CST); __atomic_load_n(&stage, __ATOMIC_SEQ_CST) != 2;) usleep(20);
    so_lock(m);
}
#define so_lock test_lock
#include "../fuzz/fuzz_cache.c"
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#if defined(__SANITIZE_THREAD__) // the thread sanitizer does not support fork
#define WITH_FORK 0
#else
#define WITH_FORK 1
#endif

static void replay(void) {
    char path[4096], name[4400];
    snprintf(path, sizeof path, "%.*s/crashes/cache", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__);
    DIR *d = opendir(path);
    CHECK(d, "%s", path);
    static u8 b[4096];
    for (struct dirent *e; d && (e = readdir(d));) if (e->d_name[0] != '.') {
        snprintf(name, sizeof name, "%s/%s", path, e->d_name);
        FILE *f = fopen(name, "rb");
        LLVMFuzzerTestOneInput(b, fread(b, 1, sizeof b, f)); // aborts when something is wrong
        fclose(f);
        CHECK(true);
    }
    if (d) closedir(d);
    for (u32 i = 0; i < 1500; i++) {
        u32 n = 200 + i % 1000;
        for (u32 k = 0; k < n; k++) b[k] = (u8)so_hash(&(u32[2]){ i, k }, 8, 4);
        if (i & 1) for (u32 k = 1; k < n; k += 3) b[k] = (u8)(b[k] % 27); // in this range the fuzzer simulates no failures and no damage
        LLVMFuzzerTestOneInput(b, n);
        CHECK(true);
    }
}

// Test pictures describe themselves: they hold their key, their variant, a number, and bytes that follow from these.
static u32 fill_in(u8 *b, u64 key, u32 variant, u32 number) {
    u32 says[4] = { (u32)key, variant, number, 100 + (u32)(so_hash(&(u32[2]){ (u32)key, number }, 8, 6) % 20000) };
    memcpy(b, says, 16);
    for (u32 i = 16; i < says[3]; i++) b[i] = (u8)(says[0] * 7 + variant * 3 + number + i);
    return says[3];
}
static bool is_right(const u8 *b, size_t size, u64 key, u32 variant) {
    static __thread u8 want[20100];
    u32 says[4];
    if (size < 100) return false;
    memcpy(says, b, 16);
    return says[0] == key && says[1] == variant && says[3] == size && fill_in(want, key, variant, says[2]) == size && !memcmp(want, b, size);
}

static so_cache *shared;
static void *work(void *arg) {
    static __thread u8 b[20100];
    u32 me = (u32)(size_t)arg, seed = me * 77 + 1, hits = 0;
    char path[4096];
    for (u32 i = 0; i < 4000; i++) {
        seed = seed * 1103515245u + 12345;
        u32 op = seed >> 16 & 15, key = 1 + (seed >> 20) % 60, variant = seed >> 28 & 1;
        u8 *got;
        size_t size;
        if (op < 5) CHECK(!so_cache_put(shared, key, variant, b, fill_in(b, key, variant, i)));
        else if (op < 14) { if (so_cache_get(shared, key, variant, &got, &size)) { CHECK(is_right(got, size, key, variant)); so_free(got); hits++; } }
        else if (op == 14 && me == 0 && key < 8) CHECK(!so_cache_clear(shared));
        else if (op == 14) so_cache_forget(shared, key);
        else so_cache_path(shared, key, variant, ".jpg", path, sizeof path);
    }
    CHECK(hits > 100, "%u", hits);
    return NULL;
}
static void test_threads(void) {
    empty_folder();
    CHECK(!so_cache_open(folder, 1500000, &shared));
    pthread_t t[8];
    for (size_t i = 0; i < 8; i++) pthread_create(&t[i], NULL, work, (void *)i);
    for (size_t i = 0; i < 8; i++) pthread_join(t[i], NULL);
    CHECK(!so_cache_clear(shared) && !files_there());
    so_cache_close(shared);
}

// A put, a path or a forget that has looked into the cache but gets to write only after the cache was cleared. Nothing
// may be left behind.
static void *late(void *arg) {
    u8 b[4000] = { 1 };
    char path[4096];
    wait_at = &shared->writing;
    if (arg == (void *)0) CHECK(!so_cache_put(shared, 5, 0, b, sizeof b));
    if (arg == (void *)1) CHECK(!so_cache_path(shared, 6, 0, ".jpg", path, sizeof path));
    if (arg == (void *)2) so_cache_forget(shared, 6);
    return NULL;
}
static void test_clear_under_way(void) {
    u8 b[4000] = { 2 }, *got;
    size_t size;
    empty_folder();
    CHECK(!so_cache_open(folder, 1500000, &shared));
    for (size_t i = 0; i < 3; i++) {
        pthread_t one;
        CHECK(!so_cache_put(shared, 6, 0, b, sizeof b));
        stage = 0;
        pthread_create(&one, NULL, late, (void *)i);
        while (__atomic_load_n(&stage, __ATOMIC_SEQ_CST) != 1) usleep(20);
        CHECK(!so_cache_clear(shared));
        __atomic_store_n(&stage, 2, __ATOMIC_SEQ_CST);
        pthread_join(one, NULL);
        CHECK(!files_there() && !so_cache_get(shared, 5, 0, &got, &size) && !so_cache_get(shared, 6, 0, &got, &size), "%u", (u32)i);
    }
    so_cache_close(shared);
}

// A child process puts pictures and reports each one. It is killed at any moment. Everything it reported must be there
// and correct afterwards.
static void test_kills(u32 rounds) {
    static u8 b[20100];
    empty_folder();
    u32 next = 1, first = 1;
    for (u32 round = 0; round < rounds; round++) {
        int said[2];
        CHECK(!pipe(said));
        pid_t child = fork();
        if (!child) {
            so_cache *c;
            if (so_cache_open(folder, 1u << 30, &c)) _exit(1);
            for (u32 k = next;; k++) { if (so_cache_put(c, k, 0, b, fill_in(b, k, 0, round)) || write(said[1], &k, 4) != 4) _exit(1); }
        }
        close(said[1]);
        usleep(200 + (u32)so_hash(&round, 4, 7) % 6000);
        kill(child, SIGKILL);
        waitpid(child, NULL, 0);
        for (u32 k; read(said[0], &k, 4) == 4;) next = k + 1;
        close(said[0]);
        so_cache *c;
        CHECK(!so_cache_open(folder, 1u << 30, &c));
        u8 *got;
        size_t size;
        for (u32 k = SO_MAX(first, next > 300 ? next - 300 : 1); k < next; k++) {
            bool there = so_cache_get(c, k, 0, &got, &size);
            CHECK(there && is_right(got, size, k, 0), "picture %u of %u", k, next);
            so_free(got);
        }
        if (so_cache_get(c, next, 0, &got, &size)) { CHECK(is_right(got, size, next, 0)); so_free(got); } // it was killed before it could report this one
        if (round % 2) so_cache_close(c); else die(c);
    }
    CHECK(!rounds || next > rounds, "%u pictures", next);
}

// Killed while it clears the cache: the cache opens and works, and what is still there is the newest entry of its key.
static void test_kills_in_clear(u32 rounds) {
    static u8 b[20100];
    u32 *newest = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0), some = 0;
    CHECK(newest != MAP_FAILED);
    for (u32 round = 0; round < rounds; round++) {
        int how;
        empty_folder();
        pid_t child = fork();
        if (!child) {
            so_cache *c;
            if (so_cache_open(folder, 3000000, &c)) _exit(1);
            for (u32 i = 1; i <= 250; i++) { u32 k = 1 + i * 7 % 40; if (so_cache_put(c, k, 0, b, fill_in(b, k, 0, i))) _exit(1); newest[k] = i; }
            die_in = 1 + (int)round;
            so_cache_clear(c);
            _exit(0);
        }
        waitpid(child, &how, 0);
        CHECK(WIFSIGNALED(how) || (WIFEXITED(how) && !WEXITSTATUS(how)));
        so_cache *c;
        u8 *got;
        size_t size;
        CHECK(!so_cache_open(folder, 3000000, &c));
        u32 left = 0;
        for (u32 k = 1; k <= 40; k++) if (so_cache_get(c, k, 0, &got, &size)) {
            CHECK(is_right(got, size, k, 0) && !memcmp(got + 8, &newest[k], 4), "an old picture of %u", k);
            so_free(got);
            left++;
        }
        some += WIFSIGNALED(how) && left;
        CHECK(!so_cache_put(c, 1, 0, b, fill_in(b, 1, 0, 999)) && so_cache_get(c, 1, 0, &got, &size));
        so_free(got);
        CHECK(!so_cache_clear(c) && !files_there());
        so_cache_close(c);
    }
    CHECK(!rounds || some >= 15, "%u in the middle", some);
    munmap(newest, 4096);
}

static void test_full(void) {
    static u8 b[20100];
    so_cache *c;
    u8 *got;
    size_t size;
    empty_folder();
    CHECK(so_cache_open(NULL, 5, &c) == SOTTO_BAD_ARGUMENT && so_cache_open("", 5, &c) == SOTTO_BAD_ARGUMENT);
    CHECK(!so_cache_open(folder, 4000000, &c));
    CHECK(so_cache_put(c, 1, 0, b, 0) == SOTTO_BAD_ARGUMENT && so_cache_put(c, 1, 0, b, 1u << 31) == SOTTO_BAD_ARGUMENT);
    for (u32 k = 1; k <= 3000; k++) {
        CHECK(!so_cache_put(c, k, 0, b, fill_in(b, k, 0, 0)));
        CHECK(c->bytes <= 4000000);
        if (k % 40) continue;
        CHECK(so_cache_get(c, 7, 0, &got, &size), "what is used stays: %u", k);
        so_free(got);
    }
    u32 newest = 0, oldest = 0;
    for (u32 k = 2900; k <= 3000; k++) if (so_cache_get(c, k, 0, &got, &size)) { newest++; so_free(got); }
    for (u32 k = 8; k <= 2000; k++) if (so_cache_get(c, k, 0, &got, &size)) { oldest++; so_free(got); }
    CHECK(newest == 101 && !oldest, "%u %u", newest, oldest);
    CHECK(c->bytes > 3500000, "%llu of 4000000 used", (unsigned long long)c->bytes);
    char path[4096], first[4096], small[8];
    for (u32 k = 0; k < 17; k++)
        CHECK(so_cache_path(c, 2950 + k, 0, ".jpg", k ? path : first, sizeof path) && !access(k ? path : first, R_OK) && !access(first, R_OK) == (k < 16), "%u",
            k);
    CHECK(!so_cache_given(c, 2950, 0, ".jpg", path, sizeof path) && so_cache_given(c, 2966, 0, ".jpg", path, sizeof path) && !unlink(path));
    CHECK(!so_cache_given(c, 2966, 0, ".jpg", path, sizeof path) && so_cache_path(c, 2966, 0, ".jpg", path, sizeof path) &&
        so_cache_given(c, 2966, 0, ".jpg", path, sizeof path));
    CHECK(so_cache_above(c, 2966, 0, 2048) == 0);
    for (u32 v = 100; v <= 300; v += 100) so_cache_put(c, 2966, v, "x", 1);
    CHECK(so_cache_above(c, 2966, 0, 2048) == 100 && so_cache_above(c, 2966, 100, 2048) == 200 && !so_cache_above(c, 2966, 0, 99) &&
        !so_cache_above(c, 2966, 300, 2048));
    so_cache_forget(c, 2966); // the picture of this key was replaced
    CHECK(!so_cache_given(c, 2966, 0, ".jpg", path, sizeof path) && !so_cache_path(c, 2966, 0, ".jpg", path, sizeof path));
    CHECK(!so_cache_put(c, 2966, 0, b, fill_in(b, 2966, 0, 1)) && !so_cache_given(c, 2966, 0, ".jpg", path, sizeof path));
    CHECK(so_cache_path(c, 2966, 0, ".jpg", path, sizeof path) && so_cache_given(c, 2966, 0, ".jpg", path, sizeof path));
    CHECK(so_cache_path(c, 3000, 0, ".jpg", path, sizeof path) && !strcmp(path + strlen(path) - 4, ".jpg"));
    CHECK(!so_cache_path(c, 3000, 0, ".jpg", small, sizeof small) && !so_cache_path(c, 3000, 0, ".far-too-long", path, sizeof path) &&
        !so_cache_path(c, 1, 0, ".jpg", path, sizeof path));
    so_cache_close(c);
    empty_folder();
}

int main(int n, char **v) {
    replay();
    test_threads();
    test_clear_under_way();
    test_kills_in_clear(WITH_FORK ? 40 : 0);
    test_kills(WITH_FORK ? n > 1 ? (u32)atoi(v[1]) : 60 : 0);
    test_full();
    return test_end("cache");
}
