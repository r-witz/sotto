// Plays files one after the other through a sound card and prints what the engine reports about the output. Used by
// tests/audio_sink.sh, and for measuring processor load.
// usage: play BACKEND(system|alsa|null) DEVICE|- [direct] [rest] [volume=X] [stop=SECONDS] [flip] [watch]
// [pause=SECONDS] FILE...
// flip: turns the resting mode on and off every 0.7 s.
// watch: asks for the position every 5 ms and compares it with the clock, to see whether it advances steadily.
#include "../src/audio.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static int news = 1;
static void changed(void *u) { (void)u; pthread_mutex_lock(&lock); news = 1; pthread_cond_signal(&wake); pthread_mutex_unlock(&lock); }

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    ae_device_config c = {.backend = !strcmp(argv[1], "alsa") ? AE_BACKEND_ALSA : !strcmp(argv[1], "null") ? AE_BACKEND_NULL : AE_BACKEND_SYSTEM,
        .name = strcmp(argv[2], "-") ? argv[2] : NULL};
    int i = 3, rest = 0, flip = 0, watch = 0;
    double volume = 1, stop = 0, pause = 0;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "direct")) c.direct = 1;
        else if (!strcmp(argv[i], "rest")) rest = 1;
        else if (!strcmp(argv[i], "flip")) flip = 1;
        else if (!strcmp(argv[i], "watch")) watch = 1;
        else if (!strncmp(argv[i], "volume=", 7)) volume = atof(argv[i] + 7);
        else if (!strncmp(argv[i], "pause=", 6)) pause = atof(argv[i] + 6);
        else if (!strncmp(argv[i], "stop=", 5)) stop = atof(argv[i] + 5);
        else break;
    }
    ae_player *p;
    ae_device *d;
    ae_source *s;
    ae_player_create(&(ae_player_config){.format = AE_F32, .changed = changed}, &p);
    ae_player_set_volume(p, volume);
    ae_result r = ae_device_open(p, &c, &d);
    if (r != AE_OK) { printf("device: %s\n", ae_result_text(r)); return 1; }
    ae_device_rest(d, rest);
    int first = i, last = argc - 1;
    if ((r = ae_source_open_path(argv[i], &s)) != AE_OK) { printf("%s: %s\n", argv[i], ae_result_text(r)); return 1; }
    ae_player_set_current(p, s, &(ae_track){.id = (uint64_t)(i - first + 1)});
    ae_player_play(p);
    for (double t0 = 0, first_at = 0, low = 1e9, high = -1e9, next = 0; watch;) { // the first seconds
        struct timespec t;
        nanosleep(&(struct timespec){0, 5000000}, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t);
        double now = (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
        ae_player_state st;
        ae_player_get_state(p, &st);
        double at = st.rate ? (double)st.position / st.rate : 0;
        if (at < 0.5) continue;
        if (!t0) { t0 = now; first_at = at; next = now + 0.7; }
        double off = (at - first_at) - (now - t0);
        low = off < low ? off : low; high = off > high ? off : high;
        if (flip && now > next) { ae_device_rest(d, rest = !rest); next = now + 0.7; }
        if (now - t0 > 6) { printf("place against the clock: %.1f ms early to %.1f ms late\n", high * 1000, -low * 1000); break; }
    }
    if (pause > 0) { nanosleep(&(struct timespec){(time_t)pause, 0}, NULL); ae_player_pause(p); }
    struct timespec end;
    clock_gettime(CLOCK_REALTIME, &end);
    end.tv_sec += stop > 0 ? (time_t)stop : 100000;
    for (int over = 0; !over;) {
        pthread_mutex_lock(&lock);
        while (!news && !over) over = pthread_cond_timedwait(&wake, &lock, &end) != 0;
        news = 0;
        pthread_mutex_unlock(&lock);
        ae_event e;
        while (ae_player_poll_event(p, &e)) {
            ae_output o;
            ae_player_get_output(p, &o);
            if (e.type == AE_EVENT_TRACK_STARTED) {
                printf("track %d: %u Hz %u ch %u bits; ring %u Hz, format %d; card %u Hz %u ch format %d, exclusive %d; "
                    "bit-perfect %d, untouched %d, why 0x%x\n", (int)e.track,
                    o.source.rate, o.source.channels, o.source.bits,
                    o.rate, (int)o.format, o.device_rate, o.device_channels, (int)o.device_format, o.exclusive, o.bit_perfect, o.untouched, o.why);
                if (i < last && ae_source_open_path(argv[++i], &s) == AE_OK) ae_player_set_next(p, s, &(ae_track){.id = (uint64_t)(i - first + 1)});
            } else if (e.type == AE_EVENT_ENDED) over = 1;
            else printf("event %d: %s\n", (int)e.type, ae_result_text(e.result));
            fflush(stdout);
        }
        ae_device_event v;
        while ((v = ae_device_poll_event(d))) printf("device event %d\n", (int)v);
        if (ae_device_finished(d)) { printf("device: %s\n", ae_result_text(ae_device_error(d))); over = 1; }
    }
    ae_player_state st;
    ae_player_get_state(p, &st);
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    printf("ended %d at %d of %d, late %d frames, latency %.3f s, %.3f s of processor, slept %ld times\n", st.ended, (int)st.position, (int)st.frames,
        (int)st.underrun_frames, st.latency,
        (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + 1e-6 * (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec), u.ru_nvcsw);
    ae_device_close(d);
    ae_player_destroy(p);
    return 0;
}
