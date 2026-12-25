// Cycles per byte and time per MB for reading songs from real answers of servers. usage: bench_net FILE ARRAY [ROUNDS]
// Unlike the time, the cycles do not depend on the clock rate, which a warm machine lowers. They are 0 where the system
// does not allow counting (needs Linux, pinned to one core).
// With -DRIVAL and yyjson.c it also measures yyjson. Both add up the same fields, so the work is the same and the
// compiler cannot remove it.
#include "../src/net.h"
#include <stdio.h>
#include <stdlib.h>
#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#if defined(RIVAL)
#include "yyjson.h"
#endif

static const char *const texts[] = { "id", "Id", "title", "Name", "album", "Album", "albumId", "AlbumId", "artist", "AlbumArtist", "artistId", "suffix",
    "coverArt", "created", "DateCreated", "displayArtist", "musicBrainzId" };
static const char *const numbers[] = { "track", "IndexNumber", "year", "ProductionYear", "discNumber", "ParentIndexNumber", "duration", "RunTimeTicks", "size",
    "bitRate", "samplingRate", "bitDepth", "channelCount" };
// Compares names as server.c does: the size first, then the bytes.
static struct { so_str name; bool text; } fields[SO_LEN(texts) + SO_LEN(numbers)];
static void prepare(void) {
    for (u32 i = 0; i < SO_LEN(fields); i++) {
        fields[i].text = i < SO_LEN(texts);
        fields[i].name = so_str_of(fields[i].text ? texts[i] : numbers[i - SO_LEN(texts)]);
    }
}

static u64 one(so_json *j) {
    u64 sum = 0;
    so_str key;
    char room[8192];
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        u32 i = 0;
        while (i < SO_LEN(fields) && !(fields[i].name.size == key.size && fields[i].name.at[0] == key.at[0] &&
            !memcmp(fields[i].name.at, key.at, key.size))) i++;
        if (i == SO_LEN(fields)) so_json_skip(j);
        else if (fields[i].text) sum += so_json_string(j, room, sizeof room).size;
        else sum += (u64)so_json_int(j);
    }
    return sum;
}
static u64 find(so_json *j, so_str array) { // enters objects until the array is found
    u64 sum = 0;
    so_str key;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, array)) { if (so_json_array(j)) while (so_json_item(j)) sum += one(j); }
        else if (so_json_peek(j) == SO_JSON_OBJECT) sum += find(j, array);
        else so_json_skip(j);
    }
    return sum;
}
static u64 whole(const char *bytes, size_t size, const char *array) {
    so_json j = so_json_open(bytes, size);
    u64 n = find(&j, so_str_of(array));
    return so_json_done(&j) ? n : 0;
}
static u64 skip(const char *bytes, size_t size, const char *array) {
    (void)array;
    so_json j = so_json_open(bytes, size);
    so_json_skip(&j);
    return so_json_done(&j);
}
static void row(void *user, so_str array, so_json *j) { (void)array; *(u64 *)user += one(j); }
static u64 pieces(const char *bytes, size_t size, const char *array) {
    char names[64] = { 0 };
    u64 sum = 0;
    snprintf(names, sizeof names - 1, "%s", array);
    so_json_rows r = { .names = names, .each = row, .user = &sum };
    for (size_t at = 0; at < size; at += 16384) if (!so_json_feed(&r, bytes + at, SO_MIN(size - at, (size_t)16384))) return 0;
    so_json j = so_json_open(r.rest, r.rest_size);
    so_json_skip(&j);
    if (!so_json_done(&j)) sum = 0;
    so_json_rows_free(&r);
    return sum;
}
#if defined(RIVAL)
static yyjson_val *yy_find(yyjson_val *v, const char *array) {
    yyjson_val *at = yyjson_obj_get(v, array), *k;
    yyjson_obj_iter it = yyjson_obj_iter_with(v);
    while (!at && (k = yyjson_obj_iter_next(&it))) if (yyjson_is_obj(yyjson_obj_iter_get_val(k))) at = yy_find(yyjson_obj_iter_get_val(k), array);
    return at;
}
static u64 yy(const char *bytes, size_t size, const char *array) {
    yyjson_doc *d = yyjson_read(bytes, size, 0);
    yyjson_val *a = yy_find(yyjson_doc_get_root(d), array), *e;
    u64 sum = 0;
    yyjson_arr_iter it = yyjson_arr_iter_with(a);
    while ((e = yyjson_arr_iter_next(&it))) {
        for (u32 i = 0; i < SO_LEN(texts); i++) sum += yyjson_get_len(yyjson_obj_get(e, texts[i]));
        for (u32 i = 0; i < SO_LEN(numbers); i++) sum += (u64)yyjson_get_num(yyjson_obj_get(e, numbers[i]));
    }
    yyjson_doc_free(d);
    return sum;
}
static u64 yy_tree(const char *bytes, size_t size, const char *array) {
    (void)array;
    yyjson_doc *d = yyjson_read(bytes, size, 0);
    yyjson_doc_free(d);
    return d != NULL;
}
#endif

static u64 cycles(void) {
    u64 n = 0;
#if defined(__linux__)
    static int file = -1;
    struct perf_event_attr a = { .type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = PERF_COUNT_HW_CPU_CYCLES, .exclude_kernel = 1, .exclude_hv = 1 };
    if (file < 0) file = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
    if (file < 0 || read(file, &n, sizeof n) != sizeof n) n = 0;
#endif
    return n;
}

static int by_value(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
int main(int argc, char **argv) {
    if (argc < 3) return 1;
    u32 rounds = argc > 3 ? (u32)SO_MAX(1, SO_MIN(atoi(argv[3]), 1000)) : 60;
    prepare();
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 1;
    size_t room = 64u << 20, size;
    char *bytes = malloc(room);
    if (!bytes) return 1;
    size = fread(bytes, 1, room, f);
    fclose(f);
    struct { const char *name; u64 (*run)(const char *, size_t, const char *); double ms[1000], cycles[1000]; u64 sum; } way[] = {
        { .name = "so_json, whole", .run = whole }, { .name = "so_json, 16 KB pieces", .run = pieces }, { .name = "so_json_skip", .run = skip },
#if defined(RIVAL)
        { .name = "yyjson, fields", .run = yy }, { .name = "yyjson, tree only", .run = yy_tree },
#endif
    };
    for (u32 r = 0; r < rounds; r++) for (u32 w = 0; w < SO_LEN(way); w++) {
        double t = so_now();
        u64 c = cycles();
        way[w].sum = way[w].run(bytes, size, argv[2]);
        way[w].cycles[r] = (double)(cycles() - c);
        way[w].ms[r] = so_now() - t;
    }
    for (u32 w = 0; w < SO_LEN(way); w++) {
        qsort(way[w].ms, rounds, sizeof(double), by_value);
        qsort(way[w].cycles, rounds, sizeof(double), by_value);
        printf("%-24s %6.2f cycles/byte %6.3f ms/MB  (sum %llu)\n", way[w].name, way[w].cycles[rounds / 2] / (double)size,
            way[w].ms[rounds / 2] / ((double)size / 1e6), (unsigned long long)way[w].sum);
    }
    free(bytes);
    return 0;
}
