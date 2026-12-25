// Time from the bytes of a cover to its pixels, and the most memory this takes. usage: bench_image [RUNS] FILE...
#include "../src/image.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static u8 *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    u8 *p = malloc(*size);
    if (fread(p, 1, *size, f) != *size) exit(1);
    fclose(f);
    return p;
}

static long memory(const char *what) { // in kB; Linux only
    char line[256];
    long kb = 0;
    FILE *f = fopen("/proc/self/status", "r");
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, what, strlen(what))) kb = atol(line + strlen(what));
    if (f) fclose(f);
    return kb;
}

// The most memory used in addition to the file itself, measured in a new process whose heap is still empty.
static double kb_for(const char *self, const char *path, u32 side) {
    char number[16], text[32] = "";
    int fd[2];
    snprintf(number, sizeof number, "%u", side);
    if (pipe(fd)) return 0;
    if (!fork()) {
        dup2(fd[1], 1);
        execl(self, self, "memory", number, path, (char *)NULL);
        _exit(1);
    }
    close(fd[1]);
    if (read(fd[0], text, sizeof text - 1) < 0) text[0] = 0;
    close(fd[0]);
    wait(NULL);
    return atof(text);
}

// The cost of a cover that is already in the cache: from its JPEG at quality 90 to pixels.
static void small_ones(const u8 *p, size_t size, u32 runs, double *ms) {
    for (u32 side = 96; side <= 640; side = side == 96 ? 320 : side * 2) {
        so_image m, again;
        u8 *file;
        size_t n;
        if (so_image_decode(p, size, side, &m) || so_image_jpeg(&m, 90, &file, &n)) return;
        for (u32 r = 0; r < runs; r++) { double t = so_now(); so_image_jpeg(&m, 90, &file, &n); ms[r] = so_now() - t; if (r + 1 < runs) so_free(file); }
        qsort(ms, runs, sizeof *ms, by_size);
        printf("    %u: %.1f kB, written in %.3f", side, (double)n / 1024, ms[runs / 2]);
        for (u32 r = 0; r < runs; r++) { double t = so_now(); so_image_decode(file, n, 0, &again); ms[r] = so_now() - t; so_free(again.rgba); }
        qsort(ms, runs, sizeof *ms, by_size);
        printf(", read in %.3f ms", ms[runs / 2]);
        so_free(file);
        so_free(m.rgba);
    }
    printf("\n");
}

int main(int n, char **a) {
    static const u32 sides[] = { 96, 320, 640 };
    if (n == 4 && !strcmp(a[1], "memory")) {
        so_image m;
        size_t size;
        u8 *p = read_file(a[3], &size);
        long before = memory("VmRSS:");
        FILE *f = fopen("/proc/self/clear_refs", "w"); // resets the highest value so far
        if (f) { fputs("5", f); fclose(f); }
        i32 r = so_image_decode(p, size, (u32)atoi(a[2]), &m);
        printf("%ld", memory("VmHWM:") - before);
        return r;
    }
    u32 runs = n > 1 ? (u32)SO_MAX(1, SO_MIN(atoi(a[1]), 1000)) : 1;
    double *ms = malloc(runs * sizeof *ms), sum[3] = { 0 }, most[3] = { 0 };
    printf("%-28s %8s %8s %8s ms, median of %u | most memory, kB\n", "", "96", "320", "640", runs);
    for (int i = 2; i < n; i++) {
        size_t size;
        u8 *p = read_file(a[i], &size);
        if (!p) continue;
        const char *name = strrchr(a[i], '/');
        printf("%-28s", name ? name + 1 : a[i]);
        double kb[3];
        for (u32 s = 0; s < 3; s++) {
            kb[s] = kb_for(a[0], a[i], sides[s]);
            for (u32 r = 0; r < runs; r++) {
                so_image m;
                double t = so_now();
                if (so_image_decode(p, size, sides[s], &m)) printf(" failed");
                ms[r] = so_now() - t;
                so_free(m.rgba);
            }
            qsort(ms, runs, sizeof *ms, by_size);
            printf(" %8.3f", ms[runs / 2]);
            sum[s] += ms[runs / 2];
            most[s] = SO_MAX(most[s], kb[s]);
        }
        printf(" | %8.0f %8.0f %8.0f\n", kb[0], kb[1], kb[2]);
        if (getenv("SO_SMALL")) small_ones(p, size, runs, ms);
        free(p);
    }
    if (n > 2)
        printf("%-28s %8.3f %8.3f %8.3f | %8.0f %8.0f %8.0f\n", "mean, most", sum[0] / (n - 2), sum[1] / (n - 2), sum[2] / (n - 2), most[0], most[1], most[2]);
    free(ms);
    return 0;
}
