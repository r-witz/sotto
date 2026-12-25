// A simulated sound card: the ALSA functions that src/audio_dop.c looks up, with every error a real card can return. It
// checks each DoP frame it is given. tests/audio.sh builds it as a shared library for test_audio_dop_faults, which
// passes it to ae_dop_open. No sound system is touched.
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define E __attribute__((visibility("default")))
E struct fake {
    int trouble;            // how many of 100 writes go wrong
    // bit 0: takes only a part; 1: EPIPE, underrun; 2: EINTR; 3: EAGAIN; 4: takes 0 frames; 5: ESTRPIPE, suspended; 6:
    // ENODEV, unplugged
    int kinds;
    int odd_buffer, bits, only_format, fail_prepare;
    unsigned long frames, runs, wrong, foreign, buffer;
    int opened, started;
    unsigned last;          // the marker of the previous frame; 0: the card has just started
    uint32_t seed;
} fake;
static int width;
static unsigned channels;
static uint32_t dice(uint32_t n) { fake.seed = fake.seed * 1664525u + 1013904223u; return (fake.seed >> 8) % n; }
E int snd_pcm_open(void **p, const char *n, int s, int m) { (void)n; (void)s; (void)m; *p = &fake; fake.opened++; return 0; }
E int snd_pcm_close(void *p) { (void)p; fake.opened--; return 0; }
E int snd_pcm_nonblock(void *p, int n) { (void)p; (void)n; return 0; }
E int snd_pcm_prepare(void *p) { (void)p; fake.last = 0; fake.runs++; return fake.fail_prepare && fake.runs > 1 ? -EIO : 0; }
E int snd_pcm_drop(void *p) { (void)p; return 0; }
E int snd_pcm_delay(void *p, long *d) { (void)p; *d = (long)dice(3) - 1; return dice(9) ? 0 : -EPIPE; }
E long snd_pcm_writei(void *p, const void *from, unsigned long n) {
    (void)p;
    if (fake.trouble && dice(100) < (uint32_t)fake.trouble) {
        int k = (int)dice(7);
        if (fake.kinds & 1 << k) switch (k) {
            case 0: n = 1 + dice((uint32_t)n); break;
            case 1: return -EPIPE;
            case 2: return -EINTR;
            case 3: return -EAGAIN;
            case 4: return 0;
            case 5: return -ESTRPIPE;
            case 6: return -ENODEV;
        }
    }
    const uint8_t *x = from;
    int size = width == 32 ? 3 : 4;
    for (unsigned long i = 0; i < n; i++) for (unsigned c = 0; c < channels; c++, x += size) {
        const uint8_t *top = x + (width == 10) ;
        unsigned mark = top[2];
        if ((mark != 0x05 && mark != 0xFA) || (c ? mark != fake.last : mark == fake.last)) fake.wrong++;
        if (width == 10 && x[0]) fake.wrong++;
        if (top[0] != 0x69 || top[1] != 0x69) fake.foreign++;
        fake.last = mark;
    }
    fake.frames += n;
    if (dice(4) == 0) nanosleep(&(struct timespec){0, 200000}, NULL);
    return (long)n;
}
E int snd_pcm_hw_params_malloc(void **p) { *p = malloc(8); return 0; }
E void snd_pcm_hw_params_free(void *p) { free(p); }
E int snd_pcm_hw_params_any(void *p, void *h) { (void)p; (void)h; return 0; }
E int snd_pcm_hw_params(void *p, void *h) { (void)p; (void)h; return 0; }
E int snd_pcm_hw_params_set_rate_resample(void *p, void *h, unsigned v) { (void)p; (void)h; (void)v; return 0; }
E int snd_pcm_hw_params_set_access(void *p, void *h, int v) { (void)p; (void)h; return v == 3 ? 0 : -EINVAL; }
E int snd_pcm_hw_params_set_format(void *p, void *h, int v) {
    (void)p;
    (void)h;
    if (fake.only_format && v != fake.only_format) return -EINVAL;
    width = v;
    return 0;
}
E int snd_pcm_hw_params_set_channels(void *p, void *h, unsigned v) { (void)p; (void)h; channels = v; return 0; }
E int snd_pcm_hw_params_set_rate(void *p, void *h, unsigned v, int d) { (void)p; (void)h; (void)v; return d ? -EINVAL : 0; }
static unsigned long period;
E int snd_pcm_hw_params_set_period_size_near(void *p, void *h, unsigned long *v, int *d) { (void)p; (void)h; (void)d; period = *v; return 0; }
E int snd_pcm_hw_params_set_buffer_size_near(void *p, void *h, unsigned long *v) {
    (void)p;
    (void)h;
    *v = *v / 2 * 2 + (fake.odd_buffer ? 1 : 0);
    fake.buffer = *v;
    return 0;
}
E int snd_pcm_hw_params_get_sbits(const void *h) { (void)h; return fake.bits; }
E int snd_pcm_hw_params_test_format(void *p, void *h, int f) { (void)p; (void)h; (void)f; return 0; }
E int snd_pcm_hw_params_get_rate_max(const void *h, unsigned *r, int *d) { (void)h; (void)d; *r = 768000; return 0; }
E int snd_pcm_hw_params_get_period_size(const void *h, unsigned long *v, int *d) { (void)h; (void)d; *v = period; return 0; }
E int snd_pcm_hw_params_get_buffer_size(const void *h, unsigned long *v) { (void)h; *v = fake.buffer; return 0; }
E int snd_pcm_sw_params_malloc(void **p) { *p = malloc(8); return 0; }
E void snd_pcm_sw_params_free(void *p) { free(p); }
E int snd_pcm_sw_params_current(void *p, void *s) { (void)p; (void)s; return 0; }
E int snd_pcm_sw_params(void *p, void *s) { (void)p; (void)s; return 0; }
E int snd_pcm_sw_params_set_start_threshold(void *p, void *s, unsigned long v) { (void)p; (void)s; return v == fake.buffer ? 0 : -EINVAL; }
E int snd_pcm_sw_params_set_stop_threshold(void *p, void *s, unsigned long v) { (void)p; (void)s; return v == fake.buffer ? 0 : -EINVAL; }
