// The sound server stops answering, at each moment at which it is asked something. Closing the library must not wait
// for the server. What the library leaves behind must do no harm when the server answers late or is given up, even
// after everything else is gone or the library was opened again.
// The library has sound enabled here, because only then does it ask for outputs. But its libpulse is this file (linked
// with --wrap=dlopen), and there is no ALSA. So nothing can be heard, and the real sound system is not touched.
#include "world.h"
#include "audio_dsd.h"
#include <dlfcn.h>
#include <math.h>
#include <sys/time.h>
#include <time.h>

// ---------------------------------------------------------------------------------------------------------------- a small libpulse

enum { ANSWERS, DEAF, GIVEN_UP }; // GIVEN_UP: the connection fails. The real libpulse does this after 30 s, this one after PATIENCE
#define PATIENCE 4.0 // s
static _Atomic int server, loops, streams, asked, cut_off; // loops: open now. cut_off: how loud the sound was when it ended, of 10,000
static _Atomic u64 heard;                                   // samples that are not silence
typedef struct loop loop;
typedef struct op { int state, refs; struct op *next; void (*run)(struct op *o); void *what, *call, *user; } op;
typedef struct { int format; u32 rate; u8 channels; } spec;
typedef struct { u8 channels; int map[32]; } channel_map;
typedef struct { u32 maxlength, tlength, prebuf, minreq, fragsize; } attr;
typedef struct context { loop *l; int state; void (*changed)(void *, void *); void *user; } context;
typedef struct stream {
    context *c;
    int state; bool corked;
    spec s; channel_map map; attr a;
    void (*write)(void *, size_t, void *); void *user;
    struct { struct timeval at; u64 out; } told;         // the playback position at this time
    float *ring; size_t room; u64 in, out; double since; // counted in floats; since: when the count began
} stream;
// deaf: since when it waits in vain
struct loop { void *api; pthread_mutex_t lock; pthread_cond_t wake; bool woken, quit; context *c; stream *s; op *ops; double deaf; };
#define P __attribute__((visibility("default"), used))
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

static op *ask(loop *l, void (*run)(op *), void *what, void *call, void *user)
{
    if (l->c && l->c->state > 4) return NULL; // as libpulse does after the connection failed
    op *o = calloc(1, sizeof *o), **at = &l->ops;
    *o = (op){ 0, 2, NULL, run, what, call, user };
    while (*at) at = &(*at)->next;
    return *at = o;
}
static void op_free(op *o) { if (!--o->refs) free(o); }
P void pa_operation_unref(op *o) { op_free(o); }
P int pa_operation_get_state(op *o) { return o->state; } // 0 running, 1 done, 2 cancelled

P loop *pa_mainloop_new(void)
{
    loop *l = calloc(1, sizeof *l);
    l->api = l;
    pthread_mutex_init(&l->lock, NULL); pthread_cond_init(&l->wake, NULL);
    loops++;
    return l;
}
P void *pa_mainloop_get_api(loop *l) { return l; }
P void pa_mainloop_free(loop *l)
{
    for (op *o; (o = l->ops);) { l->ops = o->next; op_free(o); }
    pthread_mutex_destroy(&l->lock); pthread_cond_destroy(&l->wake); free(l);
    loops--;
}
static void rouse(loop *l, bool quit)
{
    pthread_mutex_lock(&l->lock);
    l->woken = true; l->quit |= quit;
    pthread_cond_signal(&l->wake);
    pthread_mutex_unlock(&l->lock);
}
P void pa_mainloop_wakeup(loop *l) { rouse(l, false); }
P void pa_mainloop_quit(loop *l, int r) { (void)r; rouse(l, true); }

static size_t frame(const stream *s) { return s->s.channels; }
static void play_until_now(stream *s)
{
    double t = now();
    u64 due = s->corked ? 0 : (u64)((t - s->since) * s->s.rate) * frame(s);
    if (due) s->since = t;
    for (; due && s->out < s->in; due--, s->out++) heard += s->ring[s->out % s->room] != 0;
}
static size_t writable(stream *s)
{
    size_t full = s->a.tlength / 4, has = (size_t)(s->in - s->out);
    return has < full ? (full - has) / frame(s) * frame(s) * 4 : 0;
}
static void end_of_sound(stream *s) // what was not played yet is never heard
{
    float loudest = 0;
    if (!s->corked) for (u64 i = s->out; i < s->in; i++) loudest = fmaxf(loudest, fabsf(s->ring[i % s->room]));
    int cut = (int)(loudest * 10000);
    if (cut > cut_off) cut_off = cut;
}
P int pa_mainloop_iterate(loop *l, int block, int *r)
{
    (void)r;
    for (;;) {
        pthread_mutex_lock(&l->lock);
        bool woken = l->woken, quit = l->quit;
        l->woken = false;
        pthread_mutex_unlock(&l->lock);
        if (quit) return -2;
        bool did = woken;
        int how = server;
        if (how != DEAF) l->deaf = 0;
        else if (!l->deaf) l->deaf = now();
        else if (now() - l->deaf > PATIENCE) how = GIVEN_UP;
        context *c = l->c;
        stream *s = l->s;
        if (c && c->state < 5 && (how == GIVEN_UP || (how == ANSWERS && c->state != 4))) { // 4: ready, 5: failed
            c->state = how == ANSWERS ? 4 : 5;
            if (c->changed) c->changed(c, c->user);
            did = true;
        }
        if (how == ANSWERS && c && c->state == 4) {
            for (op *o; (o = l->ops); did = true) { l->ops = o->next; o->run(o); o->state = 1; op_free(o); }
            if (s && s->state == 1) { s->state = 2; did = true; if (s->write) s->write(s, writable(s), s->user); }
            if (s && s->state == 2 && !s->corked) play_until_now(s);
            if (s && s->state == 2 && !s->corked && writable(s) >= s->a.minreq) { did = true; s->write(s, writable(s), s->user); }
        } else if (how == GIVEN_UP) {
            for (op *o; (o = l->ops); did = true) { l->ops = o->next; o->state = 2; op_free(o); }
            if (s && s->state < 3) { s->state = 3; did = true; }
        }
        if (did || !block) return did;
        pthread_mutex_lock(&l->lock);
        struct timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_nsec += 2000000;
        if (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; }
        if (!l->woken) pthread_cond_timedwait(&l->wake, &l->lock, &t);
        pthread_mutex_unlock(&l->lock);
    }
}
P int pa_mainloop_run(loop *l, int *r) { int k; while ((k = pa_mainloop_iterate(l, 1, r)) >= 0) {} return k; }

P context *pa_context_new(loop *l, const char *name) { (void)name; context *c = calloc(1, sizeof *c); c->l = l; return l->c = c; }
P int pa_context_connect(context *c, const char *name, int flags, const void *spawn) { (void)name; (void)flags; (void)spawn; asked++; c->state = 1; return 0; }
P void pa_context_disconnect(context *c) { c->state = 6; }
P void pa_context_unref(context *c) { if (c->l->c == c) c->l->c = NULL; free(c); }
P int pa_context_get_state(const context *c) { return c->state; }
P void pa_context_set_state_callback(context *c, void (*call)(void *, void *), void *user) { c->changed = call; c->user = user; }
P void pa_context_set_subscribe_callback(context *c, void *call, void *user) { (void)c; (void)call; (void)user; }
static void nothing(op *o) { (void)o; }
P op *pa_context_subscribe(context *c, int what, void *call, void *user) { (void)what; return ask(c->l, nothing, c, call, user); }

typedef struct {
    const char *name; u32 index; const char *description; spec s; channel_map map; u32 owner; struct { u8 channels; u32 v[32]; } volume; int mute; u32 monitor;
    const char *monitor_name; u64 latency; const char *driver; int flags; void *more; u64 configured; u32 base; int state; u32 steps, card, ports;
    void *a, *b; u8 formats; void *f;
} info;
typedef void (*info_call)(void *, const info *, int, void *);
static void tell_sink(op *o)
{
    info i = { .name = "fake", .index = 1, .description = "A fake output", .s = { 5, 48000, 2 }, .map = { 2, { 1, 2 } } };
    ((info_call)o->call)(o->what, &i, 0, o->user);
    ((info_call)o->call)(o->what, NULL, 1, o->user);
}
static void tell_end(op *o) { ((info_call)o->call)(o->what, NULL, 1, o->user); }
P op *pa_context_get_sink_info_list(context *c, info_call call, void *user) { asked++; return ask(c->l, tell_sink, c, (void *)call, user); }
P op *pa_context_get_sink_info_by_name(context *c, const char *n, info_call call, void *user) {
    (void)n;
    asked++;
    return ask(c->l, tell_sink, c, (void *)call, user);
}
P op *pa_context_get_source_info_list(context *c, info_call call, void *user) { return ask(c->l, tell_end, c, (void *)call, user); }
P op *pa_context_get_source_info_by_name(context *c, const char *n, info_call call, void *user) { (void)n; return ask(c->l, tell_end, c, (void *)call, user); }

P channel_map *pa_channel_map_init_extend(channel_map *m, unsigned n, int how)
{
    (void)how;
    m->channels = (u8)n;
    for (unsigned i = 0; i < 32; i++) m->map[i] = i < n ? (int)i + 1 : 0;
    return m;
}
P int pa_channel_map_valid(const channel_map *m) { return m->channels > 0; }
P int pa_channel_map_compatible(const channel_map *m, const spec *s) { return m->channels == s->channels; }

P stream *pa_stream_new(context *c, const char *name, const spec *s, const channel_map *m)
{
    (void)name;
    if (s->rate > 768000) return NULL; // as pa_sample_spec_valid of libpulse does
    stream *x = calloc(1, sizeof *x);
    *x = (stream){ .c = c, .s = *s, .map = *m, .corked = true };
    if (s->format != 5) abort(); // floats only
    streams++;
    return x;
}
P void pa_stream_unref(stream *s) { if (s->c->l->s == s) s->c->l->s = NULL; free(s->ring); free(s); }
P int pa_stream_connect_playback(stream *s, const char *dev, const attr *a, int flags, const void *volume, void *sync)
{
    (void)dev; (void)flags; (void)volume; (void)sync;
    asked++;
    s->a = *a;
    if (s->a.minreq == UINT32_MAX) s->a.minreq = s->a.tlength / 4;
    s->room = (size_t)s->s.rate * frame(s) * 2;
    s->ring = calloc(s->room, sizeof *s->ring);
    s->state = 1;
    s->c->l->s = s;
    return 0;
}
P int pa_stream_connect_record(stream *s, const char *d, const attr *a, int f) { (void)s; (void)d; (void)a; (void)f; return -1; }
P int pa_stream_disconnect(stream *s) { end_of_sound(s); s->corked = true; s->state = 4; return 0; }
P int pa_stream_get_state(const stream *s) { return s->state; }
P const spec *pa_stream_get_sample_spec(stream *s) { return &s->s; }
P const channel_map *pa_stream_get_channel_map(stream *s) { return &s->map; }
P const attr *pa_stream_get_buffer_attr(stream *s) { return &s->a; }
typedef void (*done_call)(void *, int, void *);
static void tell_done(op *o) { if (o->call) ((done_call)o->call)(o->what, 1, o->user); }
P op *pa_stream_set_buffer_attr(stream *s, const attr *a, done_call call, void *user)
{
    s->a.tlength = a->tlength;
    s->a.minreq = a->minreq;
    return ask(s->c->l, tell_done, s, (void *)call, user);
}
P const char *pa_stream_get_device_name(const stream *s) { (void)s; return "fake"; }
P void pa_stream_set_write_callback(stream *s, void (*call)(void *, size_t, void *), void *user) { s->write = call; s->user = user; }
P void pa_stream_set_read_callback(stream *s, void *call, void *user) { (void)s; (void)call; (void)user; }
P void pa_stream_set_suspended_callback(stream *s, void *call, void *user) { (void)s; (void)call; (void)user; }
P void pa_stream_set_moved_callback(stream *s, void *call, void *user) { (void)s; (void)call; (void)user; }
P int pa_stream_is_suspended(const stream *s) { (void)s; return 0; }
P op *pa_stream_flush(stream *s, done_call call, void *user) { return ask(s->c->l, tell_done, s, (void *)call, user); }
P op *pa_stream_drain(stream *s, done_call call, void *user) { return ask(s->c->l, tell_done, s, (void *)call, user); }
P op *pa_stream_trigger(stream *s, done_call call, void *user) { return ask(s->c->l, tell_done, s, (void *)call, user); }
static void tell_time(op *o)
{
    stream *s = o->what;
    play_until_now(s);
    gettimeofday(&s->told.at, NULL);
    s->told.out = s->out;
}
P op *pa_stream_update_timing_info(stream *s, void *call, void *user) { return ask(s->c->l, tell_time, s, call, user); }
P const void *pa_stream_get_timing_info(stream *s) { return s->told.at.tv_sec ? &s->told : NULL; }
P int pa_stream_get_latency(stream *s, u64 *us, int *negative) { *us = (s->in - s->told.out) / frame(s) * 1000000 / s->s.rate; *negative = 0; return 0; }
P int pa_stream_is_corked(const stream *s) { return s->corked; }
static void cork(op *o) { stream *s = o->what; play_until_now(s); end_of_sound(s); s->corked = true; tell_done(o); }
static void uncork(op *o) { stream *s = o->what; s->corked = false; s->since = now(); tell_done(o); }
P op *pa_stream_cork(stream *s, int on, done_call call, void *user) { return ask(s->c->l, on ? cork : uncork, s, (void *)call, user); }
P size_t pa_stream_writable_size(stream *s) { return writable(s); }
P int pa_stream_begin_write(stream *s, void **data, size_t *bytes)
{
    size_t n = writable(s);
    if (*bytes > n) *bytes = n;
    *data = n ? malloc(n) : NULL;
    return 0;
}
P int pa_stream_write(stream *s, const void *data, size_t bytes, void *call, i64 offset, int seek)
{
    (void)call; (void)offset; (void)seek;
    for (size_t i = 0; i < bytes / 4; i++) s->ring[s->in++ % s->room] = ((const float *)data)[i];
    free((void *)(uintptr_t)data);
    return 0;
}
P int pa_stream_peek(stream *s, const void **d, size_t *n) { (void)s; *d = NULL; *n = 0; return 0; }
P int pa_stream_drop(stream *s) { (void)s; return 0; }
P size_t pa_stream_readable_size(const stream *s) { (void)s; return 0; }

void *__real_dlopen(const char *name, int how);
void *__wrap_dlopen(const char *name, int how)
{
    if (name && strstr(name, "libasound")) return NULL;
    return name && strstr(name, "libpulse") ? __real_dlopen(NULL, RTLD_NOW) : __real_dlopen(name, how);
}

// ---------------------------------------------------------------------------------------------------------------- the app

static char music[800], data[800];
static double slowest[2]; // in ms: closing with a server that answers, and with one that does not
static void rest_ms(u32 ms) { nanosleep(&(struct timespec){ ms / 1000, ms % 1000 * 1000000l }, NULL); }
#define SOON(ok) do { for (int soon = 0; soon < 1000 && !(ok); soon++) rest_ms(5); CHECK(ok); } while (0) // within 5 s

static void make_wav(const char *path) // 20 s of a tone
{
    enum { RATE = 48000, FRAMES = RATE * 20 };
    u8 *b = malloc(44 + FRAMES * 4);
    memcpy(b, "RIFF....WAVEfmt \20\0\0\0\1\0\2\0\0\0\0\0\0\0\0\0\4\0\20\0data", 40);
    memcpy(b + 4, &(u32){ 36 + FRAMES * 4 }, 4); memcpy(b + 40, &(u32){ FRAMES * 4 }, 4);
    memcpy(b + 24, &(u32){ RATE }, 4); memcpy(b + 28, &(u32){ RATE * 4 }, 4);
    for (u32 i = 0; i < FRAMES; i++) { i16 v = (i16)lrint(9000 * sin(i * 0.05)); memcpy(b + 44 + i * 4, &v, 2); memcpy(b + 46 + i * 4, &v, 2); }
    file_make(path, b, 44 + FRAMES * 4, 9000);
    free(b);
}

static sotto *start(front *f)
{
    front_init(f);
    sotto_host host = { .user = f, .wake = front_wake };
    sotto *s = NULL;
    CHECK(sotto_open(&(sotto_config){ .size = sizeof(sotto_config), .data_folder = data, .host = &host }, &s) == SOTTO_OK && s);
    if (!s) exit(1);
    return f->s = s;
}
static void end(front *f, bool answers, double most, const char *where)
{
    double t = so_now();
    sotto_close(f->s);
    t = so_now() - t;
    memset(f, 0xee, sizeof *f); // fails if a late callback still uses it
    slowest[!answers] = SO_MAX(slowest[!answers], t);
    CHECK(t < most, "%s: closing took %.0f ms", where, t);
}
static void all_gone(const char *where) // waits until the threads that were left behind have released everything
{
    for (int i = 0; i < 1000 && loops; i++) rest_ms(5);
    CHECK(!loops, "%s: %d connections are left", where, loops);
    rest_ms(20);
}
static void playing(sotto *s) { u64 h = heard; sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0); SOON(heard > h + 5000); }

static void test_answers(void) // the normal case with a healthy server: the fade-out is heard to its end
{
    front f;
    for (int k = 0; k < 6; k++) {
        sotto *s = start(&f);
        SOON(sotto_output_count(s) == 2);
        cut_off = 0;
        playing(s);
        if (k % 3 == 1) { sotto_set_playing(s, 0); if (k > 3) rest_ms(300); }
        if (k % 3 == 2) { sotto_rest(s); rest_ms(k > 3 ? 3000 : 700); }
        end(&f, true, k % 3 == 2 ? 1200 : 500, k % 3 == 1 ? "paused" : k % 3 ? "in the background" : "playing");
        CHECK(cut_off < 10, "the sound was cut at %d of 10000, in round %d", cut_off, k);
        CHECK(!loops, "%d connections are left", loops);
    }
}

static void test_deaf(void)
{
    front f, g;
    for (int then = ANSWERS; then <= GIVEN_UP; then += GIVEN_UP) { // how the wait of the threads left behind ends
        // From the start.
        server = DEAF;
        int before = asked;
        start(&f);
        SOON(asked > before);
        end(&f, false, 1000, "the outputs are listed");
        CHECK(loops > 0, "nothing waited: this shows nothing");
        server = then;
        all_gone("the outputs are listed");

        // Opened again while the previous one still waits.
        server = DEAF;
        before = asked;
        start(&f);
        SOON(asked > before);
        end(&f, false, 1000, "the first of two");
        before = asked;
        sotto *s = start(&g);
        SOON(asked > before);
        server = then;
        if (then == ANSWERS) { SOON(sotto_output_count(s) == 2); playing(s); }
        end(&g, true, 1000, "the second of two");
        all_gone("one after the other");

        // The server stops while music plays, while it is paused, just before play is pressed, and when the list is
        // asked for.
        for (int k = 0; k < 3; k++) {
            server = ANSWERS;
            s = start(&f);
            SOON(sotto_output_count(s) == 2);
            if (k < 2) playing(s);
            if (k == 1) { sotto_set_playing(s, 0); rest_ms(300); }
            server = DEAF;
            before = asked;
            if (k) sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0);
            if (k == 2) SOON(asked > before); else rest_ms(100);
            end(&f, false, 2000, k == 0 ? "stopped while music plays" : k == 1 ? "stopped while paused" : "stopped before play");
            CHECK(loops > 0, "nothing waited in part %d: this shows nothing", k);
            server = then;
            all_gone("stopped later");
        }
    }
    server = ANSWERS;
}

static u32 rnd(u32 n) { static u64 s = 0x1234567; s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (u32)((s >> 32) * n >> 32); }
static void test_random(u32 rounds)
{
    front f;
    for (u32 i = 0; i < rounds; i++) {
        server = rnd(4) ? ANSWERS : DEAF;
        sotto *s = start(&f);
        for (u32 k = rnd(8); k; k--) {
            u32 what = rnd(8);
            if (what < 2) sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0);
            else if (what == 2) sotto_set_playing(s, 0);
            else if (what == 3) sotto_seek(s, rnd(20000));
            else if (what == 4) server = DEAF;
            else if (what == 5) server = rnd(3) ? ANSWERS : GIVEN_UP;
            else if (what == 6) sotto_use_output(s, rnd(2) ? "" : "fake");
            else sotto_set_volume(s, (float)rnd(100) / 100);
            rest_ms(rnd(60));
        }
        end(&f, server == ANSWERS, 2200, "random");
        rest_ms(rnd(20));
        if (rnd(2)) { server = rnd(2) ? ANSWERS : GIVEN_UP; if (rnd(2)) all_gone("random"); } // otherwise the next library is opened while this one waits
    }
    server = GIVEN_UP;
    all_gone("the end of random");
    server = ANSWERS;
}

// DSD is converted to PCM at an eighth of its rate. From DSD256 on no sound server accepts that rate, so the library
// must ask for a lower one.
static void test_fast(const char *room)
{
    char folder[900], path[1000];
    front f;
    snprintf(folder, sizeof folder, "%s/fast", room);
    snprintf(data, sizeof data, "%s/data fast", room);
    folder_make(folder);
    for (u32 k = 0; k < 10; k++) { // DSD64 to DSD1024, in both rate families
        size_t n;
        u32 rate = (k & 1 ? 48000 : 44100) * (64u << k / 2);
        u8 *b = dsd_file(k % 3 ? 0 : 2, k, rate, 2, rate / 8 * 2, &n);
        snprintf(path, sizeof path, "%s/%u.%s", folder, k, k % 3 ? "dsf" : "dff");
        file_make(path, b, n, 9000);
        free(b);
    }
    sotto *s = start(&f);
    CHECK(sotto_use_files(s) == SOTTO_OK && sotto_add_folder(s, folder) == SOTTO_OK);
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 10 && !scanning(s));
    for (sotto_id id = 1; id <= 10; id++) {
        sotto_track t = { 0 };
        sotto_player now = { 0 };
        CHECK(sotto_get_tracks(s, &id, 1, &t) == 1 && t.format.codec == SOTTO_CODEC_DSD && t.length == 2000, "%u ms", t.length);
        u64 h = heard;
        CHECK(sotto_play(s, SOTTO_TRACK, id, 0, 0) == SOTTO_OK);
        double end = so_now() + 5000;
        while ((heard < h + 100000 || now.position < 200) && so_now() < end) { rest_ms(5); sotto_get_player(s, &now); }
        CHECK(heard >= h + 100000 && now.track == id && now.position >= 200,
            "%u Hz is not heard: %u samples, at %.0f ms", t.format.rate, (u32)(heard - h), now.position);
        front_read(&f);
    }
    CHECK(!f.count[SOTTO_EVENT_PROBLEM], "%s", sotto_problem_text(f.last[SOTTO_EVENT_PROBLEM].problem));
    end(&f, true, 1000, "after DSD");
}

int main(int argc, char **argv) // argument: the number of random rounds
{
    const char *room = work_make("deaf");
    snprintf(music, sizeof music, "%s/music", room);
    snprintf(data, sizeof data, "%s/data", room);
    folder_make(music);
    char path[900];
    snprintf(path, sizeof path, "%s/tone.wav", music);
    make_wav(path);
    front f;
    sotto *s = start(&f);
    CHECK(sotto_use_files(s) == SOTTO_OK && sotto_add_folder(s, music) == SOTTO_OK);
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 1 && !scanning(s));
    end(&f, true, 1000, "the first start");
    test_answers();
    test_deaf();
    test_random(argc > 1 ? (u32)atoi(argv[1]) : 40);
    test_fast(room);
    printf("deaf: %d streams, %d questions to the server; closing took %.0f ms at most, with a server that does not answer %.0f\n",
        streams, asked, slowest[0], slowest[1]);
    return test_end("deaf");
}
