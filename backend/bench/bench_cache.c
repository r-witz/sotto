// The picture cache compared with one file for each picture. Each cover is stored in two sizes, with byte counts like
// those of real ones. usage: bench_cache FOLDER [ALBUMS]
// "cold" means that the system was told to forget the files. Times are for one picture, in microseconds unless marked
// ms.
#include "../src/image.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3; }
static u32 size_of(u32 k) { return (k & 1 ? 28000 : 4200) + (u32)so_hash(&k, 4, 1) % 3000; }
static int by_time(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static void each_file(const char *folder, u32 what) { // 0: read its size, 1: drop it from memory, 2: delete it
    DIR *d = opendir(folder);
    char p[4400];
    struct stat s;
    for (struct dirent *e; d && (e = readdir(d));) if (e->d_name[0] != '.') {
        snprintf(p, sizeof p, "%s/%s", folder, e->d_name);
        if (what == 0) stat(p, &s);
        else if (what == 2) unlink(p);
        else { int f = open(p, O_RDONLY); fsync(f); posix_fadvise(f, 0, 0, POSIX_FADV_DONTNEED); close(f); }
    }
    if (d) closedir(d);
}

static u8 *plain_get(const char *folder, u32 k, size_t *size) {
    char p[4400];
    struct stat s;
    snprintf(p, sizeof p, "%s/%016x-%u.jpg", folder, k / 2 + 1, k & 1);
    int f = open(p, O_RDONLY);
    if (f < 0 || fstat(f, &s)) return NULL;
    u8 *b = so_resize(NULL, (size_t)s.st_size, 1);
    *size = (size_t)read(f, b, (size_t)s.st_size);
    close(f);
    return b;
}
static void plain_put(const char *folder, u32 k, const u8 *b, u32 size) { // the file is written completely or not at all
    char p[4400], t[4400];
    snprintf(p, sizeof p, "%s/%016x-%u.jpg", folder, k / 2 + 1, k & 1);
    snprintf(t, sizeof t, "%s/part", folder);
    int f = open(t, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    if (write(f, b, size) != (ssize_t)size) abort();
    close(f);
    rename(t, p);
}

int main(int n, char **v) {
    if (n < 2) return 1;
    u32 count = (n > 2 ? (u32)atoi(v[2]) : 5000) * 2;
    static u8 bytes[40000];
    static double took[4000];
    for (u32 i = 0; i < sizeof bytes; i++) bytes[i] = (u8)so_hash(&i, 4, 9);
    for (u32 own = 0; own < 2; own++) {
        char folder[4096];
        snprintf(folder, sizeof folder, "%s/%s", v[1], own ? "own" : "plain");
        mkdir(v[1], 0700);
        mkdir(folder, 0700);
        each_file(folder, 2);
        so_cache *c = NULL;
        if (own) so_cache_open(folder, 1u << 30, &c);
        double t = now();
        for (u32 k = 0; k < count; k++) { if (own) so_cache_put(c, k / 2 + 1, k & 1, bytes, size_of(k)); else plain_put(folder, k, bytes, size_of(k)); }
        printf("%-5s put %6.1f", own ? "own" : "plain", (now() - t) / count);
        if (own) so_cache_close(c);
        for (u32 cold = 2; cold--;) {
            if (cold) each_file(folder, 1);
            size_t size;
            u8 *b;
            t = now();
            if (own) { so_cache_open(folder, 1u << 30, &c); so_cache_get(c, 1, 0, &b, &size); so_free(b); }
            else each_file(folder, 0); // to know the total size
            printf(" | %s: start %6.2f ms", cold ? "cold" : "warm", (now() - t) / 1000);
            for (u32 i = 0; i < SO_LEN(took); i++) {
                u32 k = (u32)(so_hash(&i, 4, cold) % count);
                t = now();
                if (own) { if (!so_cache_get(c, k / 2 + 1, k & 1, &b, &size)) abort(); } else b = plain_get(folder, k, &size);
                took[i] = now() - t;
                if (size != size_of(k)) abort();
                so_free(b);
            }
            qsort(took, SO_LEN(took), sizeof *took, by_time);
            printf(", get %6.1f, 99%% %6.1f", took[SO_LEN(took) / 2], took[SO_LEN(took) * 99 / 100]);
            if (own) so_cache_close(c);
        }
        printf("\n");
        t = now();
        each_file(folder, 2);
        rmdir(folder);
        printf("      delete all %.1f ms\n", (now() - t) / 1000);
    }
    return 0;
}
