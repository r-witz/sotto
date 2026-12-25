// The real-time side of the audio engine: the time of one ae_player_render call, and the wake-ups per second, processor
// time and memory of a player with the silent device. usage: callback FILE [FILE_FOR_CONVERSION]
#include "../src/audio.h"
#include "audio_util.h"
#include <dirent.h>
#include <sys/resource.h>
#include <unistd.h>

static double wall(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

enum { FRAMES = 512, CALLS = 40000 };
static double v[CALLS];

static void timing(const char *label, const char *path, ae_player_config c, double volume, int eq, double crossfade) {
    size_t size;
    uint8_t *mem = load(path, &size);
    c.manual = 1;
    ae_player *p;
    if (ae_player_create(&c, &p)) exit(1);
    ae_player_set_volume(p, volume);
    if (eq) ae_player_set_equaliser(p, (double[AE_EQ_BANDS]){3, -2, 1, 4, -5, 2, 1, -1, 3, -4});
    ae_player_set_crossfade(p, crossfade);
    ae_source *s;
    ae_source_open_memory(mem, size, &s);
    ae_player_set_current(p, s, &(ae_track){.id = 1, .gain_db = 0});
    ae_player_play(p);
    static double out[FRAMES * AE_MAX_CHANNELS];
    int n = 0, late = 0;
    while (n < CALLS) {
        ae_event e;
        while (ae_player_poll_event(p, &e)) if (e.type == AE_EVENT_TRACK_STARTED) {
            ae_source_open_memory(mem, size, &s);
            ae_player_set_next(p, s, &(ae_track){.id = 1, .gain_db = 0});
        }
        while (ae_player_pump(p)) {}
        if (ae_player_format_changed(p, NULL, NULL)) { uint32_t r, ch; ae_player_accept_format(p, &r, &ch); continue; }
        double t = wall();
        size_t got = ae_player_render(p, out, FRAMES);
        v[n++] = (wall() - t) * 1e6;
        late += got < FRAMES;
    }
    qsort(v, CALLS, sizeof *v, cmp_double);
    printf("  %-34s median %6.2f us, 99.9 %% %6.2f us, worst %7.2f us (short calls: %d)\n", label, v[CALLS / 2], v[CALLS - CALLS / 1000], v[CALLS - 1], late);
    ae_player_destroy(p);
    free(mem);
}

static long status(const char *path, const char *key) {
    FILE *f = fopen(path, "r");
    char line[256];
    long x = 0;
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, key, strlen(key))) x = atol(line + strlen(key));
    if (f) fclose(f);
    return x;
}
static long switches(void) { // of all threads but this one
    long sum = 0;
    char path[300];
    DIR *d = opendir("/proc/self/task");
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || atoi(e->d_name) == getpid()) continue;
        snprintf(path, sizeof path, "/proc/self/task/%s/status", e->d_name);
        sum += status(path, "voluntary_ctxt_switches:");
    }
    if (d) closedir(d);
    return sum;
}
static double cpu(void) {
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6;
}

static void playing(const char *path, uint32_t rate) {
    long before = status("/proc/self/status", "VmRSS:");
    ae_player *p;
    ae_device *d;
    ae_source *s;
    if (ae_player_create(&(ae_player_config){.format = AE_S32, .rate = rate}, &p) || ae_source_open_path(path, &s)) exit(1);
    ae_player_set_current(p, s, &(ae_track){.id = 1, .gain_db = 0});
    ae_player_play(p);
    if (ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL}, &d)) exit(1);
    usleep(2000000); // skip the start
    long s0 = switches();
    double c0 = cpu();
    enum { SECONDS = 15 };
    for (int i = 0; i < SECONDS; i++) usleep(1000000);
    ae_player_state st;
    ae_player_get_state(p, &st);
    printf("  output %6u Hz: %5.1f wake-ups per second, %.3f %% of one processor, %ld kB more memory, %llu frames late\n", rate ? rate : st.rate,
        (double)(switches() - s0) / SECONDS,
           (cpu() - c0) / SECONDS * 100, status("/proc/self/status", "VmRSS:") - before, (unsigned long long)st.underrun_frames);
    ae_device_close(d);
    ae_player_destroy(p);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *f = argv[1], *g = argc > 2 ? argv[2] : argv[1];
    printf("one call for %d frames, stereo:\n", FRAMES);
    timing("untouched, 32-bit out", f, (ae_player_config){.format = AE_S32}, 1, 0, 0);
    timing("untouched, 16-bit out", f, (ae_player_config){.format = AE_S16}, 1, 0, 0);
    timing("volume and dither to 16 bit", f, (ae_player_config){.format = AE_S16}, 0.5, 0, 0);
    timing("equaliser, 16-bit out", f, (ae_player_config){.format = AE_S16}, 1, 1, 0);
    timing("resampled to 48 kHz, float out", g, (ae_player_config){.format = AE_F32, .rate = 48000, .channels = 2}, 1, 0, 0);
    timing("all of it, crossfade 3 s", g, (ae_player_config){.format = AE_S16, .rate = 48000, .channels = 2}, 0.5, 1, 3);
    printf("playing %s:\n", f);
    playing(f, 0);
    playing(f, 48000);
    return 0;
}
