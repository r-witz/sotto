// The basics that every module uses: memory, text storage, hashing, UTF-8, threads, time and random bytes.
// What each function promises is written in base.h.
#include "base.h"
#include <stdlib.h>
#include <time.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <errno.h>
#include <unistd.h>
#if !defined(SO_NO_THREADS)
#include <dlfcn.h>
#include <sched.h>
#include <sys/resource.h>
#endif
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__linux__) || defined(__APPLE__)
#include <sys/random.h>
#endif
#endif

// ---- Memory ----
#if defined(SO_TEST)
static u64 fail_in;
void so_fail_alloc(u64 nth) { __atomic_store_n(&fail_in, nth, __ATOMIC_SEQ_CST); }
static bool fails(void) {
    u64 n = __atomic_load_n(&fail_in, __ATOMIC_RELAXED);
    while (n && !__atomic_compare_exchange_n(&fail_in, &n, n - 1, true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}
    return n == 1;
}
#else
static inline bool fails(void) { return false; }
#endif

void *so_alloc(size_t count, size_t size) { return fails() ? NULL : calloc(count ? count : 1, size ? size : 1); }

void *so_resize(void *old, size_t count, size_t size) {
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes) || fails()) return NULL;
    return realloc(old, bytes ? bytes : 1);
}

void so_free(void *p) { free(p); }

bool so_reserve_(void **items, u32 *room, u64 need, size_t size) {
    if (need <= *room) return true;
    if (need > UINT32_MAX) return false;
    u64 more = SO_MIN(SO_MAX(need, (u64)*room + *room / 2 + 8), (u64)UINT32_MAX);
    void *p = so_resize(*items, (size_t)more, size);
    if (!p) return false;
    *items = p;
    *room = (u32)more;
    return true;
}

// ---- Text ----
so_str so_str_of(const char *zero_ended) {
    if (!zero_ended) return SO_STR("");
    size_t n = strlen(zero_ended);
    return (so_str){ zero_ended, n > UINT32_MAX ? UINT32_MAX : (u32)n };
}

bool so_str_same(so_str a, so_str b) { return a.size == b.size && (!a.size || !memcmp(a.at, b.at, a.size)); }

typedef struct so_block { struct so_block *before; size_t used, size; char bytes[]; } so_block;
typedef struct so_name { u32 hash, size; const char *at; } so_name; // at NULL: free
struct so_pool { so_block *block; size_t bytes; so_name *names; u32 count, mask; };

so_pool *so_pool_new(void) { return so_alloc(1, sizeof(so_pool)); }

void so_pool_free(so_pool *p) {
    if (!p) return;
    for (so_block *b = p->block; b;) { so_block *before = b->before; so_free(b); b = before; }
    so_free(p->names);
    so_free(p);
}

const char *so_pool_add(so_pool *p, so_str text) {
    if (!text.size) return "";
    size_t need = (size_t)text.size + 1;
    so_block *b = p->block;
    if (!b || b->size - b->used < need) {
        // A long text gets a block of its own, linked behind the current one, so that the rest of the current block
        // stays usable.
        bool alone = need > 8192;
        size_t size = alone ? need : 65536 - sizeof(so_block);
        so_block *n = so_resize(NULL, 1, sizeof(so_block) + size);
        if (!n) return NULL;
        n->used = 0;
        n->size = size;
        p->bytes += sizeof(so_block) + size;
        if (alone && b) { n->before = b->before; b->before = n; }
        else { n->before = b; p->block = n; }
        b = n;
    }
    char *at = b->bytes + b->used;
    memcpy(at, text.at, text.size);
    at[text.size] = 0;
    b->used += need;
    return at;
}

const char *so_pool_intern(so_pool *p, so_str text) {
    if (!text.size) return "";
    if (!p->names || (u64)p->count * 4 >= (u64)p->mask * 3) {
        u32 room = p->names ? (p->mask + 1) * 2 : 256;
        so_name *names = room ? so_alloc(room, sizeof *names) : NULL;
        if (!names) return NULL;
        for (u32 i = 0; p->names && i <= p->mask; i++) if (p->names[i].at) {
            u32 j = p->names[i].hash & (room - 1);
            while (names[j].at) j = (j + 1) & (room - 1);
            names[j] = p->names[i];
        }
        so_free(p->names);
        p->names = names;
        p->mask = room - 1;
    }
    u32 hash = (u32)so_hash(text.at, text.size, 0), i = hash & p->mask;
    for (; p->names[i].at; i = (i + 1) & p->mask)
        if (p->names[i].hash == hash && p->names[i].size == text.size && !memcmp(p->names[i].at, text.at, text.size)) return p->names[i].at;
    const char *at = so_pool_add(p, text);
    if (at) { p->names[i] = (so_name){ hash, text.size, at }; p->count++; }
    return at;
}

// ---- Hashes ----
// The mixing function of wyhash (public domain): one 64 x 64 -> 128 bit multiplication for every 16 bytes. One thing
// differs from wyhash: b is added at the end. Without it, a factor a of 0 or ~0 gives the same result for every b, and
// everything hashed before that point is lost.
static inline u64 mix(u64 a, u64 b, bool wide) {
#if defined(__SIZEOF_INT128__)
    if (wide) { __uint128_t r = (__uint128_t)a * b; return ((u64)r ^ (u64)(r >> 64)) + b; }
#endif
    (void)wide;
    u64 al = (u32)a, ah = a >> 32, bl = (u32)b, bh = b >> 32, ll = al * bl, lh = al * bh, hl = ah * bl, middle = (ll >> 32) + (u32)lh + (u32)hl;
    return ((middle << 32 | (u32)ll) ^ (ah * bh + (lh >> 32) + (hl >> 32) + (middle >> 32))) + b;
}
static inline u64 hash(const u8 *p, size_t size, u64 seed, bool wide) {
    const u64 k0 = 0xa0761d6478bd642f, k1 = 0xe7037ed1a0b428db, k2 = 0x8ebc6af09c88c6e3, k3 = 0x589965cc75374cc3;
    size_t n = size;
    u64 a, b;
    seed ^= k0;
    if (size > 16) {
        if (n > 48) { // three lanes: a multiplication takes longer than starting the next one
            u64 second = seed, third = seed;
            for (; n > 48; n -= 48, p += 48) {
                seed = mix(so_l64(p) ^ k1, so_l64(p + 8) ^ seed, wide);
                second = mix(so_l64(p + 16) ^ k2, so_l64(p + 24) ^ second, wide);
                third = mix(so_l64(p + 32) ^ k3, so_l64(p + 40) ^ third, wide);
            }
            seed ^= second ^ third;
        }
        for (; n > 16; n -= 16, p += 16) seed = mix(so_l64(p) ^ k1, so_l64(p + 8) ^ seed, wide);
        a = so_l64(p + n - 16);
        b = so_l64(p + n - 8);
    } else if (size >= 4) {
        a = (u64)so_l32(p) << 32 | so_l32(p + (size >> 3) * 4);
        b = (u64)so_l32(p + size - 4) << 32 | so_l32(p + size - 4 - (size >> 3) * 4);
    } else {
        a = size ? (u64)p[0] << 16 | (u64)p[size >> 1] << 8 | p[size - 1] : 0;
        b = 0;
    }
    return mix(k1 ^ size, mix(a ^ k2, b ^ seed, wide), wide);
}
u64 so_hash(const void *bytes, size_t size, u64 seed) { return hash(bytes, size, seed, true); }
#if defined(SO_TEST)
u64 so_hash_narrow(const void *bytes, size_t size, u64 seed) { return hash(bytes, size, seed, false); }
#endif

// CRC-32C, one byte at a time. A table of 1 KB is enough, because only small things are checked this way; large ones
// use so_hash.
static const u32 crc_table[256] = {
    0x00000000, 0xf26b8303, 0xe13b70f7, 0x1350f3f4, 0xc79a971f, 0x35f1141c, 0x26a1e7e8, 0xd4ca64eb, 0x8ad958cf, 0x78b2dbcc, 0x6be22838, 0x9989ab3b,
    0x4d43cfd0, 0xbf284cd3, 0xac78bf27, 0x5e133c24, 0x105ec76f, 0xe235446c, 0xf165b798, 0x030e349b, 0xd7c45070, 0x25afd373, 0x36ff2087, 0xc494a384,
    0x9a879fa0, 0x68ec1ca3, 0x7bbcef57, 0x89d76c54, 0x5d1d08bf, 0xaf768bbc, 0xbc267848, 0x4e4dfb4b, 0x20bd8ede, 0xd2d60ddd, 0xc186fe29, 0x33ed7d2a,
    0xe72719c1, 0x154c9ac2, 0x061c6936, 0xf477ea35, 0xaa64d611, 0x580f5512, 0x4b5fa6e6, 0xb93425e5, 0x6dfe410e, 0x9f95c20d, 0x8cc531f9, 0x7eaeb2fa,
    0x30e349b1, 0xc288cab2, 0xd1d83946, 0x23b3ba45, 0xf779deae, 0x05125dad, 0x1642ae59, 0xe4292d5a, 0xba3a117e, 0x4851927d, 0x5b016189, 0xa96ae28a,
    0x7da08661, 0x8fcb0562, 0x9c9bf696, 0x6ef07595, 0x417b1dbc, 0xb3109ebf, 0xa0406d4b, 0x522bee48, 0x86e18aa3, 0x748a09a0, 0x67dafa54, 0x95b17957,
    0xcba24573, 0x39c9c670, 0x2a993584, 0xd8f2b687, 0x0c38d26c, 0xfe53516f, 0xed03a29b, 0x1f682198, 0x5125dad3, 0xa34e59d0, 0xb01eaa24, 0x42752927,
    0x96bf4dcc, 0x64d4cecf, 0x77843d3b, 0x85efbe38, 0xdbfc821c, 0x2997011f, 0x3ac7f2eb, 0xc8ac71e8, 0x1c661503, 0xee0d9600, 0xfd5d65f4, 0x0f36e6f7,
    0x61c69362, 0x93ad1061, 0x80fde395, 0x72966096, 0xa65c047d, 0x5437877e, 0x4767748a, 0xb50cf789, 0xeb1fcbad, 0x197448ae, 0x0a24bb5a, 0xf84f3859,
    0x2c855cb2, 0xdeeedfb1, 0xcdbe2c45, 0x3fd5af46, 0x7198540d, 0x83f3d70e, 0x90a324fa, 0x62c8a7f9, 0xb602c312, 0x44694011, 0x5739b3e5, 0xa55230e6,
    0xfb410cc2, 0x092a8fc1, 0x1a7a7c35, 0xe811ff36, 0x3cdb9bdd, 0xceb018de, 0xdde0eb2a, 0x2f8b6829, 0x82f63b78, 0x709db87b, 0x63cd4b8f, 0x91a6c88c,
    0x456cac67, 0xb7072f64, 0xa457dc90, 0x563c5f93, 0x082f63b7, 0xfa44e0b4, 0xe9141340, 0x1b7f9043, 0xcfb5f4a8, 0x3dde77ab, 0x2e8e845f, 0xdce5075c,
    0x92a8fc17, 0x60c37f14, 0x73938ce0, 0x81f80fe3, 0x55326b08, 0xa759e80b, 0xb4091bff, 0x466298fc, 0x1871a4d8, 0xea1a27db, 0xf94ad42f, 0x0b21572c,
    0xdfeb33c7, 0x2d80b0c4, 0x3ed04330, 0xccbbc033, 0xa24bb5a6, 0x502036a5, 0x4370c551, 0xb11b4652, 0x65d122b9, 0x97baa1ba, 0x84ea524e, 0x7681d14d,
    0x2892ed69, 0xdaf96e6a, 0xc9a99d9e, 0x3bc21e9d, 0xef087a76, 0x1d63f975, 0x0e330a81, 0xfc588982, 0xb21572c9, 0x407ef1ca, 0x532e023e, 0xa145813d,
    0x758fe5d6, 0x87e466d5, 0x94b49521, 0x66df1622, 0x38cc2a06, 0xcaa7a905, 0xd9f75af1, 0x2b9cd9f2, 0xff56bd19, 0x0d3d3e1a, 0x1e6dcdee, 0xec064eed,
    0xc38d26c4, 0x31e6a5c7, 0x22b65633, 0xd0ddd530, 0x0417b1db, 0xf67c32d8, 0xe52cc12c, 0x1747422f, 0x49547e0b, 0xbb3ffd08, 0xa86f0efc, 0x5a048dff,
    0x8ecee914, 0x7ca56a17, 0x6ff599e3, 0x9d9e1ae0, 0xd3d3e1ab, 0x21b862a8, 0x32e8915c, 0xc083125f, 0x144976b4, 0xe622f5b7, 0xf5720643, 0x07198540,
    0x590ab964, 0xab613a67, 0xb831c993, 0x4a5a4a90, 0x9e902e7b, 0x6cfbad78, 0x7fab5e8c, 0x8dc0dd8f, 0xe330a81a, 0x115b2b19, 0x020bd8ed, 0xf0605bee,
    0x24aa3f05, 0xd6c1bc06, 0xc5914ff2, 0x37faccf1, 0x69e9f0d5, 0x9b8273d6, 0x88d28022, 0x7ab90321, 0xae7367ca, 0x5c18e4c9, 0x4f48173d, 0xbd23943e,
    0xf36e6f75, 0x0105ec76, 0x12551f82, 0xe03e9c81, 0x34f4f86a, 0xc69f7b69, 0xd5cf889d, 0x27a40b9e, 0x79b737ba, 0x8bdcb4b9, 0x988c474d, 0x6ae7c44e,
    0xbe2da0a5, 0x4c4623a6, 0x5f16d052, 0xad7d5351
};
u32 so_crc32(u32 crc, const void *bytes, size_t size) {
    const u8 *p = bytes;
    for (crc = ~crc; size--;) crc = crc >> 8 ^ crc_table[(crc ^ *p++) & 255];
    return ~crc;
}

// ---- UTF-8 ----
u32 so_utf8_next(const char **at, const char *end) {
    const u8 *p = (const u8 *)*at;
    size_t left = (size_t)(end - *at);
    u32 c = p[0], need = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 4;
    *at += 1;
    if (!need) return c;
    if (need == 4 || left <= need) return 0xfffd;
    c &= 0x3fu >> need;
    for (u32 i = 1; i <= need; i++) { if ((p[i] & 0xc0) != 0x80) return 0xfffd; c = c << 6 | (p[i] & 0x3f); }
    if (c < (need == 1 ? 0x80u : need == 2 ? 0x800u : 0x10000u) || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) return 0xfffd;
    *at += need;
    return c;
}

u32 so_utf8_put(char out[4], u32 c) {
    if (c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) c = 0xfffd;
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xc0 | c >> 6); out[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { out[0] = (char)(0xe0 | c >> 12); out[1] = (char)(0x80 | (c >> 6 & 63)); out[2] = (char)(0x80 | (c & 63)); return 3; }
    out[0] = (char)(0xf0 | c >> 18); out[1] = (char)(0x80 | (c >> 12 & 63)); out[2] = (char)(0x80 | (c >> 6 & 63)); out[3] = (char)(0x80 | (c & 63));
    return 4;
}

// ---- Threads ----
#if defined(SO_NO_THREADS)
void so_mutex_init(so_mutex *m) { (void)m; }
void so_mutex_free(so_mutex *m) { (void)m; }
void so_lock(so_mutex *m) { (void)m; }
void so_unlock(so_mutex *m) { (void)m; }
void so_cond_init(so_cond *c) { (void)c; }
void so_cond_free(so_cond *c) { (void)c; }
void so_cond_signal(so_cond *c) { (void)c; }
void so_cond_all(so_cond *c) { (void)c; }
bool so_cond_wait(so_cond *c, so_mutex *m, i64 ms) { (void)c; (void)m; (void)ms; return false; }
bool so_thread_start(so_thread *t, void (*run)(void *), void *arg, const char *name, so_priority priority) {
    (void)t;
    (void)run;
    (void)arg;
    (void)name;
    (void)priority;
    return false;
}
void so_thread_join(so_thread *t) { (void)t; }
void so_thread_leave(so_thread *t) { (void)t; }
u32 so_cpu_count(void) { return 1; }
#else
typedef struct so_start { void (*run)(void *); void *arg; so_priority priority; char name[16]; } so_start;
static so_start *start_of(void (*run)(void *), void *arg, const char *name, so_priority priority) {
    so_start *s = so_alloc(1, sizeof *s);
    if (!s) return NULL;
    s->run = run; s->arg = arg; s->priority = priority;
    size_t n = name ? strlen(name) : 0;
    memcpy(s->name, name ? name : "", SO_MIN(n, sizeof s->name - 1));
    return s;
}
#if defined(_WIN32)
_Static_assert(sizeof(SRWLOCK) == sizeof(so_mutex) && sizeof(CONDITION_VARIABLE) == sizeof(so_cond), "base.h");
void so_mutex_init(so_mutex *m) { InitializeSRWLock((SRWLOCK *)m); } void so_mutex_free(so_mutex *m) { (void)m; }
void so_lock(so_mutex *m) { AcquireSRWLockExclusive((SRWLOCK *)m); } void so_unlock(so_mutex *m) { ReleaseSRWLockExclusive((SRWLOCK *)m); }
void so_cond_init(so_cond *c) { InitializeConditionVariable((CONDITION_VARIABLE *)c); } void so_cond_free(so_cond *c) { (void)c; }
void so_cond_signal(so_cond *c) { WakeConditionVariable((CONDITION_VARIABLE *)c); }
void so_cond_all(so_cond *c) { WakeAllConditionVariable((CONDITION_VARIABLE *)c); }
bool so_cond_wait(so_cond *c, so_mutex *m, i64 ms) {
    return SleepConditionVariableSRW((CONDITION_VARIABLE *)c, (SRWLOCK *)m, ms < 0 ? INFINITE : (DWORD)SO_MIN(ms, 0x7fffffff), 0) != 0;
}
static DWORD WINAPI thread_main(void *arg) {
    so_start s = *(so_start *)arg;
    so_free(arg);
    if (s.priority == SO_PRIORITY_LOW) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    s.run(s.arg);
    return 0;
}
bool so_thread_start(so_thread *t, void (*run)(void *), void *arg, const char *name, so_priority priority) {
    so_start *s = start_of(run, arg, name, priority);
    if (s && !(t->p = CreateThread(NULL, 0, thread_main, s, 0, NULL))) { so_free(s); s = NULL; }
    return s != NULL;
}
void so_thread_join(so_thread *t) { WaitForSingleObject(t->p, INFINITE); CloseHandle(t->p); }
void so_thread_leave(so_thread *t) {
    HMODULE here;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)so_thread_leave, &here);
    CloseHandle(t->p);
}
u32 so_cpu_count(void) { SYSTEM_INFO i; GetSystemInfo(&i); return i.dwNumberOfProcessors ? i.dwNumberOfProcessors : 1; }
#else
void so_mutex_init(so_mutex *m) { pthread_mutex_init(m, NULL); } void so_mutex_free(so_mutex *m) { pthread_mutex_destroy(m); }
void so_lock(so_mutex *m) { pthread_mutex_lock(m); } void so_unlock(so_mutex *m) { pthread_mutex_unlock(m); }
void so_cond_init(so_cond *c) {
    pthread_condattr_t a;
    pthread_condattr_init(&a);
#if !defined(__APPLE__)
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
#endif
    pthread_cond_init(c, &a);
    pthread_condattr_destroy(&a);
}
void so_cond_free(so_cond *c) { pthread_cond_destroy(c); }
void so_cond_signal(so_cond *c) { pthread_cond_signal(c); }
void so_cond_all(so_cond *c) { pthread_cond_broadcast(c); }
bool so_cond_wait(so_cond *c, so_mutex *m, i64 ms) {
    if (ms < 0) return pthread_cond_wait(c, m) == 0;
    ms = SO_MIN(ms, (i64)1000 * 3600 * 24 * 7);
    struct timespec t;
#if defined(__APPLE__)
    t = (struct timespec){ (time_t)(ms / 1000), (long)(ms % 1000) * 1000000 };
    return pthread_cond_timedwait_relative_np(c, m, &t) != ETIMEDOUT;
#else
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += (time_t)(ms / 1000);
    t.tv_nsec += (long)(ms % 1000) * 1000000;
    if (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; }
    return pthread_cond_timedwait(c, m, &t) != ETIMEDOUT;
#endif
}
static void *thread_main(void *arg) {
    so_start s = *(so_start *)arg;
    so_free(arg);
#if defined(__APPLE__)
    pthread_setname_np(s.name);
    if (s.priority == SO_PRIORITY_LOW) pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#else
    pthread_setname_np(pthread_self(), s.name);
#if defined(__linux__)
    if (s.priority == SO_PRIORITY_LOW) setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10); // on Linux the priority is per thread
#endif
#endif
    s.run(s.arg);
    return NULL;
}
bool so_thread_start(so_thread *t, void (*run)(void *), void *arg, const char *name, so_priority priority) {
    so_start *s = start_of(run, arg, name, priority);
    if (s && pthread_create(t, NULL, thread_main, s)) { so_free(s); s = NULL; }
    return s != NULL;
}
void so_thread_join(so_thread *t) { pthread_join(*t, NULL); }
void so_thread_leave(so_thread *t) {
    Dl_info here;
    // Pins the library in memory: the thread may still run its code after the app has unloaded it.
    if (dladdr((void *)so_thread_leave, &here) && here.dli_fname) dlopen(here.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    pthread_detach(*t);
}
u32 so_cpu_count(void) { long n = sysconf(_SC_NPROCESSORS_ONLN); return n > 0 ? (u32)SO_MIN(n, 1024) : 1; }
#endif
#endif

// ---- Time and chance ----
#if defined(_WIN32)
double so_now(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return (double)t.QuadPart * 1000 / (double)f.QuadPart; }
void so_random(void *out, size_t size) { BCryptGenRandom(NULL, out, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG); }
#else
double so_now(void) {
    struct timespec t;
#if defined(__linux__)
    clock_gettime(CLOCK_BOOTTIME, &t);
#else
    clock_gettime(CLOCK_MONOTONIC, &t); // on Apple systems this clock keeps running during sleep
#endif
    return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6;
}
void so_random(void *out, size_t size) {
    for (u8 *p = out; size;) {
        size_t n = SO_MIN(size, (size_t)256);
#if defined(__ANDROID__)
        if (syscall(SYS_getrandom, p, n, 0) != (long)n) abort(); // old versions of Android have no getentropy
#else
        if (getentropy(p, n)) abort();
#endif
        p += n;
        size -= n;
    }
}
#endif
i64 so_date(void) { return (i64)time(NULL); }
