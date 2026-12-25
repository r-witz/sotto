// What every module uses: memory, text storage, hashing, threads, time and bytes. It keeps no state of its own.
#ifndef SO_BASE_H
#define SO_BASE_H

#if !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1 // must come before any system header, so include base.h first
#endif
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;

#define SO_LEN(a) (sizeof(a) / sizeof((a)[0]))
// SO_MIN and SO_MAX evaluate each argument once. They are not constant expressions: use SO_LESS and SO_MORE for array
// sizes.
#define SO_LESS(a, b) ((a) < (b) ? (a) : (b))
#define SO_MORE(a, b) ((a) > (b) ? (a) : (b))
#define SO_JOIN_(a, b) a##b
#define SO_JOIN(a, b) SO_JOIN_(a, b)
#define SO_ONCE_(a, b, x, y, op) __extension__({ __typeof__(a) x = (a); __typeof__(b) y = (b); x op y ? x : y; })
#define SO_MIN(a, b) SO_ONCE_(a, b, SO_JOIN(so_x, __COUNTER__), SO_JOIN(so_y, __COUNTER__), <)
#define SO_MAX(a, b) SO_ONCE_(a, b, SO_JOIN(so_x, __COUNTER__), SO_JOIN(so_y, __COUNTER__), >)
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wsign-compare" // gcc warns about signed literals such as 63 in these macros. clang does not, and it checks everything else
#endif

// Memory. Sizes are count * size, checked for overflow. NULL means out of memory; the old block is then unchanged.
void *so_alloc(size_t count, size_t size);            // zeroed
void *so_resize(void *old, size_t count, size_t size); // the added part is not zeroed
void so_free(void *p);
// For growing arrays: makes room for at least need items. false: out of memory, and nothing was changed.
bool so_reserve_(void **items, u32 *room, u64 need, size_t size);
#define so_reserve(items, room, need) so_reserve_((void **)(items), (room), (need), sizeof(**(items)))

// For tests, compiled only with SO_TEST: makes the nth allocation from now on fail (0: none), to walk through every
// out-of-memory path.
void so_fail_alloc(u64 nth);

// A text and its length. It does not always end with a zero.
typedef struct so_str { const char *at; u32 size; } so_str;
#define SO_STR(literal) ((so_str){ "" literal, sizeof(literal) - 1 })
so_str so_str_of(const char *zero_ended);              // NULL gives an empty text
bool so_str_same(so_str a, so_str b);

// Texts that never move until the pool is freed. Each one ends with a zero and must not contain another.
typedef struct so_pool so_pool;
so_pool *so_pool_new(void);
void so_pool_free(so_pool *p);
const char *so_pool_add(so_pool *p, so_str text);      // "" (static) for an empty text; NULL when out of memory
const char *so_pool_intern(so_pool *p, so_str text);   // equal texts give the same pointer

// Fast, spreads well, and gives the same result on every platform. Not for secrets. The files of store.c contain its
// results, so it can never change (tests/test_base.c checks that).
u64 so_hash(const void *bytes, size_t size, u64 seed);
u32 so_crc32(u32 crc, const void *bytes, size_t size); // CRC-32C; start with crc 0

// UTF-8. Reads one character and advances *at. A broken byte gives U+FFFD and advances by one. Never reads at or beyond
// end.
u32 so_utf8_next(const char **at, const char *end);
u32 so_utf8_put(char out[4], u32 character);           // returns the number of bytes written

// Little-endian (l) and big-endian (b) reads, at any alignment.
static inline u16 so_l16(const void *p) { u16 v; memcpy(&v, p, 2); return v; }
static inline u32 so_l32(const void *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u64 so_l64(const void *p) { u64 v; memcpy(&v, p, 8); return v; }
static inline u16 so_b16(const void *p) { return __builtin_bswap16(so_l16(p)); }
static inline u32 so_b32(const void *p) { return __builtin_bswap32(so_l32(p)); }
static inline u64 so_b64(const void *p) { return __builtin_bswap64(so_l64(p)); }

// Threads: pthreads, Windows threads, or none at all (SO_NO_THREADS, for the web: locks do nothing and so_thread_start
// fails).
#if defined(__wasm__)
#define SO_NO_THREADS 1
#endif
#if defined(SO_NO_THREADS)
typedef struct { char unused; } so_mutex; typedef struct { char unused; } so_cond; typedef struct { char unused; } so_thread;
#elif defined(_WIN32)
typedef struct { void *p; } so_mutex; typedef struct { void *p; } so_cond; typedef struct { void *p; } so_thread; // SRWLOCK, CONDITION_VARIABLE, HANDLE
#else
#include <pthread.h>
typedef pthread_mutex_t so_mutex; typedef pthread_cond_t so_cond; typedef pthread_t so_thread;
#endif
void so_mutex_init(so_mutex *m); void so_mutex_free(so_mutex *m); void so_lock(so_mutex *m); void so_unlock(so_mutex *m);
void so_cond_init(so_cond *c); void so_cond_free(so_cond *c); void so_cond_signal(so_cond *c); void so_cond_all(so_cond *c);
bool so_cond_wait(so_cond *c, so_mutex *m, i64 ms);    // ms < 0: no limit. false: the time ran out
typedef enum { SO_PRIORITY_NORMAL, SO_PRIORITY_LOW } so_priority; // LOW is for scans, which must not slow the app down
bool so_thread_start(so_thread *t, void (*run)(void *), void *arg, const char *name, so_priority priority);
void so_thread_join(so_thread *t);
// Detaches the thread instead of joining it. It may keep running after everything was closed, so from now on the code
// of this library stays in memory, even when the app unloads it.
void so_thread_leave(so_thread *t);
u32 so_cpu_count(void);

double so_now(void);      // milliseconds, from a clock that never goes back. It keeps running while the device sleeps, where the system has such a clock
i64 so_date(void);        // seconds since 1970
void so_random(void *out, size_t size); // random bytes from the operating system

#endif
