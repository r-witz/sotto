// How long an index takes to build and to answer. usage: bench_search LIBRARY QUERIES [ROUNDS]
// LIBRARY: lines of title, artist, album and weight, separated by tabs. QUERIES: one per line; each is searched letter
// by letter, as if typed.
#include "../src/search.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct track { so_str field[SO_INDEX_FIELDS]; u8 weight; } track;
static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, 0, SEEK_END)) { perror(path); exit(2); }
    long size = ftell(f);
    rewind(f);
    char *text = malloc((size_t)size + 1);
    if (!text || fread(text, 1, (size_t)size, f) != (size_t)size) exit(2);
    text[size] = 0;
    fclose(f);
    return text;
}
static int by_time(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "bench_search LIBRARY QUERIES [ROUNDS]\n"); return 2; }
    int rounds = argc > 3 ? atoi(argv[3]) : 5;
    track *t = NULL;
    u32 count = 0, room = 0;
    for (char *line = strtok(read_all(argv[1]), "\n"); line; line = strtok(NULL, "\n")) {
        char *f[4] = { line, "", "", "0" };
        for (int i = 1; i < 4; i++) { char *tab = strchr(f[i - 1], '\t'); if (!tab) break; *tab = 0; f[i] = tab + 1; }
        if (!so_reserve(&t, &room, count + 1)) return 2;
        t[count++] = (track){ { so_str_of(f[0]), so_str_of(f[1]), so_str_of(f[2]) }, (u8)atoi(f[3]) };
    }
    so_index *x = NULL;
    double build = 1e9;
    for (int r = 0; r < rounds; r++) {
        so_index_free(x);
        double start = so_now();
        x = so_index_new();
        for (u32 i = 0; i < count; i++) if (!so_index_put(x, i, t[i].field, t[i].weight)) return 2;
        build = SO_MIN(build, so_now() - start);
    }
    printf("%u documents: built in %.1f ms, %.1f bytes each\n", count, build, (double)so_index_bytes(x) / count);

    char **query = NULL;
    u32 queries = 0, queries_room = 0;
    for (char *line = strtok(read_all(argv[2]), "\n"); line; line = strtok(NULL, "\n")) {
        size_t size = strlen(line);
        for (size_t n = 1; n <= size; n++) {
            if (n < size && (line[n] & 0xc0) == 0x80) continue;
            if (!so_reserve(&query, &queries_room, queries + 1)) return 2;
            query[queries++] = strndup(line, n);
        }
    }
    double *times = malloc(queries * sizeof *times), sum = 0;
    so_scratch *s = so_scratch_new();
    so_hit hits[50];
    u64 found = 0;
    for (u32 i = 0; i < queries; i++) {
        double best = 1e9;
        for (int r = 0; r < rounds; r++) {
            double start = so_now();
            found += so_index_find(x, s, so_str_of(query[i]), hits, SO_LEN(hits));
            best = SO_MIN(best, so_now() - start);
        }
        times[i] = best;
        sum += best;
    }
    char slowest[400] = "";
    double under = 1e9;
    for (int k = 0; k < 8; k++) {
        u32 worst = UINT32_MAX;
        for (u32 i = 0; i < queries; i++) if (times[i] < under && (worst == UINT32_MAX || times[i] > times[worst])) worst = i;
        if (worst == UINT32_MAX) break;
        size_t used = strlen(slowest);
        snprintf(slowest + used, sizeof slowest - used, " \"%s\" %.2f", query[worst], times[worst]);
        under = times[worst];
    }
    qsort(times, queries, sizeof *times, by_time);
    printf("%u queries, letter by letter: mean %.3f ms, median %.3f, 99th of 100 %.3f, worst %.3f (%llu hits)\nslowest:%s\n",
        queries, sum / queries, times[queries / 2],
        times[queries * 99ull / 100], times[queries - 1], (unsigned long long)found, slowest);
    return 0;
}
