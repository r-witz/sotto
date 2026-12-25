// Tests base.c: locks, memory and the hash.
#include "test.h"
#include "../src/base.h"
static void add(void *p) { for (int i = 0; i < 100000; i++) { so_lock(((so_mutex **)p)[0]); ++*((long **)p)[1]; so_unlock(((so_mutex **)p)[0]); } }
// so_hash is stored in the files of store.c, so its results must never change on any platform. so_hash_narrow is the
// variant without 128-bit numbers, for 32-bit processors and the web. It is tested here on every machine.
u64 so_hash_narrow(const void *bytes, size_t size, u64 seed);
static void test_hash(void) {
    static const struct { u32 size; u64 seed, hash; } fixed[] = {
        { 0, 0, 0x98da95eee5c521a3 }, { 1, 0, 0x19d83d73fbe53f71 }, { 3, 1, 0x82215e638d8dd5e6 }, { 4, 0, 0xc83711da6da5bd41 },
        { 7, 5, 0x99e4d2fbf8efc559 }, { 8, 0, 0xab328e50c755375a }, { 15, 0, 0xcef188a2f197525c }, { 16, 0, 0x49167ef6d9fbf21c },
        { 17, 0, 0xd1af8f346dfddc9d }, { 48, 0, 0x8791cd10f027b4a1 }, { 49, 0, 0x2ae38c28f65bbb35 }, { 64, 9, 0x64151b9bfc6a9eb2 },
        { 96, 0, 0x41a7b3c277a7816c }, { 97, 0, 0xc39ace5c7ce997c2 }, { 1200, 0, 0x088db20d0a2d7d02 }, { 1200, 77, 0xdb0a09c9f78a5ce5 },
    };
    u8 b[1200];
    for (u32 i = 0; i < sizeof b; i++) b[i] = (u8)(i * 131 >> 3 ^ i * 7);
    for (u32 i = 0; i < SO_LEN(fixed); i++) {
        u64 h = so_hash(b, fixed[i].size, fixed[i].seed);
        CHECK(h == fixed[i].hash, "{ %u, %llu, 0x%016llx },", fixed[i].size, (unsigned long long)fixed[i].seed, (unsigned long long)h);
    }
    u64 all = 0;
    for (u32 size = 0; size < 1000; size++) {
        u64 h = so_hash(b + size % 9, size, all);
        CHECK(h == so_hash_narrow(b + size % 9, size, all), "%u", size);
        all = h;
    }
    CHECK(all == 0x6dbf15302b0052d1, "0x%016llx", (unsigned long long)all);
    // No eight bytes may make the hash forget what came before. These would give a factor of 0 and of ~0.
    const u64 k[3] = { 0xe7037ed1a0b428db, 0x8ebc6af09c88c6e3, 0x589965cc75374cc3 };
    for (u32 size = 112; size <= 400; size += 48) for (u32 at = 48; at + 8 <= size; at += 8) for (u32 i = 0; i < 6; i++) {
        u8 c[400];
        memcpy(c, b, size);
        memcpy(c + at, &(u64){ i & 1 ? ~k[i / 2] : k[i / 2] }, 8);
        u64 h = so_hash(c, size, 0);
        for (u32 j = 0; j < at; j += 5) {
            c[j] ^= 16;
            CHECK(so_hash(c, size, 0) != h && so_hash_narrow(c, size, 0) != h, "%u %u %u", size, at, j);
            c[j] ^= 16;
        }
    }
}

int main(void) {
    test_hash();
    CHECK(so_crc32(0, "123456789", 9) == 0xe3069283u);
    so_pool *p = so_pool_new();
    const char *first = so_pool_intern(p, SO_STR("one"));
    char t[32], big[20000]; memset(big, 'x', sizeof big);
    for (int i = 0; i < 100000; i++) {
        int n = snprintf(t, sizeof t, "name %d", i);
        so_pool_intern(p, (so_str){ t, (u32)n });
        if (i % 9999 == 0) so_pool_add(p, (so_str){ big, sizeof big });
    }
    CHECK(so_pool_intern(p, SO_STR("one")) == first && !strcmp(first, "one"));
    CHECK(so_pool_intern(p, SO_STR("name 77")) == so_pool_intern(p, SO_STR("name 77")));
    so_pool_free(p);
    for (u32 c = 1; c < 0x110000; c++)
        if (c < 0xd800 || c >= 0xe000) {
            char u[4];
            const char *at = u;
            u32 n = so_utf8_put(u, c);
            CHECK(so_utf8_next(&at, u + n) == c && at == u + n);
        }
    const char *bad[] = { "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe2\x82", "\xff" };
    for (u32 i = 0; i < SO_LEN(bad); i++) { const char *at = bad[i]; CHECK(so_utf8_next(&at, bad[i] + strlen(bad[i])) == 0xfffd && at == bad[i] + 1); }
    u32 *v = NULL, room = 0; CHECK(so_reserve(&v, &room, 100) && room >= 100); CHECK(!so_reserve(&v, &room, 1ull << 33)); so_free(v);
    so_mutex m; so_cond c; so_mutex_init(&m); so_cond_init(&c); long n = 0; void *arg[] = { &m, &n }; so_thread th[4];
    for (int i = 0; i < 4; i++) CHECK(so_thread_start(&th[i], add, arg, "test", i & 1 ? SO_PRIORITY_LOW : SO_PRIORITY_NORMAL));
    for (int i = 0; i < 4; i++) so_thread_join(&th[i]);
    CHECK(n == 400000);
    so_lock(&m); double a = so_now(); CHECK(!so_cond_wait(&c, &m, 50)); double d = so_now() - a; so_unlock(&m); CHECK(d >= 49 && d < 200, "%f", d);
    u8 r[1000] = { 0 }; so_random(r, sizeof r); CHECK(so_hash(r, sizeof r, 0) != so_hash(r, sizeof r, 1));
    return test_end("base");
}
