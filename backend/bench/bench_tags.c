// For each kind of file, the reads and bytes that so_tags_read requests, and its time with everything in memory. usage:
// bench_tags FILE...
// With -DTAGLIB (and -ltag_c) the same files are also read with TagLib, by turns.
#include "../src/tags.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(TAGLIB)
#include <tag_c.h>
#endif

enum { ROUNDS = 21, MOST = 4096 };
static u64 reads, bytes;
static i64 read_file(void *user, u64 at, void *to, size_t size) {
    ssize_t n = pread(*(int *)user, to, size, (off_t)at);
    reads++;
    bytes += n > 0 ? (u64)n : 0;
    return n;
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3; }
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double median(double *v) { qsort(v, ROUNDS, sizeof *v, by_size); return v[ROUNDS / 2]; }

static void ours(const char *path) { // includes opening the file, as with TagLib
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) exit(1);
    so_reader r = { &fd, read_file, (u64)st.st_size };
    so_tags t;
    if (so_tags_read(&r, &t)) fprintf(stderr, "%s: not read\n", path);
    so_tags_free(&t);
    close(fd);
}
static void theirs(const char *path) {
#if defined(TAGLIB)
    TagLib_File *f = taglib_file_new(path);
    if (!f) return;
    TagLib_Tag *t = taglib_file_tag(f);
    const TagLib_AudioProperties *p = taglib_file_audioproperties(f);
    if (t && p) { free(taglib_tag_title(t)); free(taglib_tag_artist(t)); free(taglib_tag_album(t)); (void)taglib_audioproperties_length(p); }
    taglib_file_free(f);
#else
    (void)path;
#endif
}

int main(int count, char **files) {
    static bool done[MOST];
    double a[ROUNDS], b[ROUNDS], whole_a = 0, whole_b = 0;
    printf("kind      files  reads/file  KB/file   us/file   TagLib us/file\n");
    for (int i = 1; i < count && i < MOST; i++) {
        const char *kind = strrchr(files[i], '.');
        u32 n = 0;
        if (done[i] || !kind) continue;
        for (int round = 0; round < ROUNDS; round++) for (int who = 0; who < 2; who++) {
            double start = now();
            n = 0;
            reads = bytes = 0;
            for (int repeat = 0; repeat < 50; repeat++) for (int k = i; k < count && k < MOST; k++) {
                const char *other = strrchr(files[k], '.');
                if (!other || strcmp(other, kind)) continue;
                done[k] = true;
                n++;
                if (who == round % 2) ours(files[k]);
                else theirs(files[k]);
            }
            (who == round % 2 ? a : b)[round] = (now() - start) / n;
            if (who == round % 2 && round == ROUNDS - 1) printf("%-9s %5u  %10.2f  %7.1f", kind + 1, n / 50, (double)reads / n, (double)bytes / n / 1024);
        }
        double x = median(a), y = median(b);
        whole_a += x;
        whole_b += y;
        printf("  %8.1f  %8.1f\n", x, y);
    }
    printf("sum of the kinds: %.1f us, TagLib %.1f us\n", whole_a, whole_b);
    return 0;
}
