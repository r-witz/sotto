// Measures what it costs to open, seek in or decode one file with the audio engine. ports/speed.sh compares two builds with it.
// usage: speed open|seek|decode RUNS FILE
// Prints a checksum of the samples and the number of frames, then instructions, cycles and microseconds of processor time, each from the cheapest run.
// Instructions and cycles are 0 where they cannot be counted. "seek" goes to 20 places and reads 1024 frames at each.
#include "../src/audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
static int counter(uint64_t what) {
    struct perf_event_attr a = {.type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = what, .exclude_kernel = 1, .exclude_hv = 1, .inherit = 1};
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
static double count(int fd) { uint64_t n = 0; return fd >= 0 && read(fd, &n, 8) == 8 ? (double)n : 0; }
#else
static int counter(uint64_t what) { return (int)what; }
static double count(int fd) { return 0 * fd; }
#define PERF_COUNT_HW_INSTRUCTIONS 0
#define PERF_COUNT_HW_CPU_CYCLES 0
#endif

static float x[4096 * AE_MAX_CHANNELS];
static uint64_t hash, frames;

static ae_result take(ae_source *s, size_t want, uint32_t channels) {
    size_t got = 0;
    ae_result r = ae_source_read(s, x, want, AE_F32, &got);
    frames += got;
    for (size_t i = 0; i < got * channels; i++) {
        uint32_t u;
        memcpy(&u, x + i, 4);
        hash = (hash ^ u) * 1099511628211ULL;
    }
    return r;
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    int fd[2] = {counter(PERF_COUNT_HW_INSTRUCTIONS), counter(PERF_COUNT_HW_CPU_CYCLES)};
    double best[3] = {1e18, 1e18, 1e18};
    for (int run = 0; run < atoi(argv[2]); run++) {
        double from[3] = {count(fd[0]), count(fd[1]), (double)clock()};
        ae_source *s;
        ae_info i;
        if (ae_source_open_path(argv[3], &s) != AE_OK) return puts("refused"), 1;
        ae_source_info(s, &i);
        hash = 1469598103934665603ULL, frames = 0;
        if (argv[1][0] == 'd') while (take(s, 4096, i.channels) == AE_OK) {}
        if (argv[1][0] == 's') for (uint64_t k = 0; k < 20; k++)
            if (ae_source_seek(s, i.frames != AE_UNKNOWN ? i.frames / 20 * ((k * 7 + 3) % 20) : 44100 * k) == AE_OK) take(s, 1024, i.channels);
        ae_source_close(s);
        double to[3] = {count(fd[0]), count(fd[1]), (double)clock()};
        for (int n = 0; n < 3; n++) if (to[n] - from[n] < best[n]) best[n] = to[n] - from[n];
    }
    printf("%016llx %llu %.0f %.0f %.0f\n", (unsigned long long)hash, (unsigned long long)frames, best[0], best[1], best[2] * 1e6 / CLOCKS_PER_SEC);
    return 0;
}
