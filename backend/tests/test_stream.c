// Tests streaming: a server in this process that can be slow, unreachable or strange, with real threads and a real
// folder; then random runs in the simulator of stream_sim.h.
// test_stream live URL FILE: plays URL from a real server and compares it with FILE, which holds the same bytes ("-":
// no comparison).
#include "test.h"
#include "inputs.h"
#include "stream_sim.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// ---- The server. The address is /KIND/NUMBER, and the bytes follow from the number ----
enum { SIZE = 3000000 };
static u8 *track[8];
static int listener, port;
static _Atomic int asked, away, rate /* bytes per ms, 0: at once */, hang, token = 1; // set by the tests
static _Atomic i64 sent;
static _Atomic int refused;
static void *serve_one(void *arg) {
    int s = (int)(intptr_t)arg;
    char in[4096], out[512];
    size_t have = 0;
    ssize_t n;
    while (have < sizeof in - 1 && (n = read(s, in + have, sizeof in - 1 - have)) > 0) {
        have += (size_t)n;
        in[have] = 0;
        if (!strstr(in, "\r\n\r\n")) continue;
        have = 0;
        asked += 1;
        char kind = in[5];
        if (kind == 'z') { while (hang) usleep(1000); break; } // sends not a single byte
        const u8 *bytes = track[atoi(in + 7) % 8];
        const char *range = strstr(in, "Range: bytes=");
        long from = 0, to = SIZE - 1;
        if (range && (kind == 'r' || kind == 's')) sscanf(range + 13, "%ld-%ld", &from, &to);
        if (kind == 's' && (!strstr(in, "X-Token: ") || atoi(strstr(in, "X-Token: ") + 9) != token)) {
            refused++;
            n = snprintf(out, sizeof out, "HTTP/1.1 401 No\r\nContent-Length: 0\r\n\r\n");
            if (write(s, out, (size_t)n) != n) break;
            continue;
        }
        int let_in = token;
        if (kind == 's') kind = 'r';
        if (kind == '4' || kind == '5') { // 5: a proxy whose server is stopped
            n = snprintf(out, sizeof out, "HTTP/1.1 404 Not Found\r\nContent-Type: %s\r\nContent-Length: 0\r\n\r\n",
                kind == '4' ? "application/json" : "text/plain");
            if (write(s, out, (size_t)n) != n) break;
            continue;
        }
        if (kind == 'h' || kind == 'j' || kind == 'k') { // a web page; Subsonic with an error; Subsonic with a wrong token
            const char *body = kind == 'h' ? "<html>Sign in to the network</html>" : kind == 'j' ?
                "{\"subsonic-response\":{\"status\":\"failed\",\"error\":{\"code\":0}}}" :
                "{\"subsonic-response\":{\"error\":{\"message\":\"no\",\"code\":40},\"status\":\"failed\"}}";
            n = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %d\r\n\r\n%s",
                kind == 'h' ? "text/html; charset=utf-8" : "application/json", (int)strlen(body), body);
            if (write(s, out, (size_t)n) != n) break;
            continue;
        }
        if (kind == 'r' && range) n = snprintf(out, sizeof out,
            "HTTP/1.1 206 Partial\r\nETag: \"%c\"\r\nContent-Range: bytes %ld-%ld/%d\r\nContent-Length: %ld\r\n\r\n", in[7], from, to, SIZE, to - from + 1);
        else if (kind == 'e') n = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\n\r\n"); // no length, and no end
        else if (kind == 't') n = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\nContent-Length: 1000000000000\r\n\r\n");
        else if (kind == 'c') n = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
        else n = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\nETag: \"%c\"\r\nContent-Length: %d\r\n\r\n", in[7], SIZE);
        if (write(s, out, (size_t)n) != n) break;
        while (from <= to) {
            long piece = SO_MIN(to - from + 1, 16384);
            if (away || token != let_in) goto close;
            while (hang) usleep(1000);
            int r = rate;
            if (r) usleep((unsigned)(piece * 1000 / r));
            if (kind == 'c') { n = snprintf(out, sizeof out, "%lx\r\n", piece); if (write(s, out, (size_t)n) != n) goto close; }
            if (write(s, bytes + from, (size_t)piece) != piece) goto close;
            if (kind == 'c' && write(s, "\r\n", 2) != 2) goto close;
            sent += piece;
            from += piece;
            if (kind == 'e' || kind == 't') from = 0;
        }
        if (kind == 'c' && write(s, "0\r\n\r\n", 5) != 5) break;
    }
close:
    close(s);
    return NULL;
}
static void *serve(void *arg) {
    int s;
    (void)arg;
    while ((s = accept(listener, NULL, NULL)) >= 0) {
        pthread_t t;
        if (away) { close(s); continue; }
        pthread_create(&t, NULL, serve_one, (void *)(intptr_t)s);
        pthread_detach(t);
    }
    return NULL;
}

// ---- The app: one thread for so_net_turn ----
typedef struct app { so_curl *curl; so_net *net; so_streams *streams; so_mutex lock; so_cond bell; bool rung, end; so_thread thread; int turns;
    _Atomic int told; char folder[64]; } app;
static void app_wake(void *user) { app *a = user; so_lock(&a->lock); a->rung = true; so_cond_all(&a->bell); so_unlock(&a->lock); }
static void app_told(void *user, u64 name) { app *a = user; (void)name; a->told++; }
static void app_turns(void *user) {
    app *a = user;
    so_lock(&a->lock);
    while (!a->end) {
        a->rung = false;
        so_unlock(&a->lock);
        i32 wait = so_net_turn(a->net);
        __atomic_add_fetch(&a->turns, 1, __ATOMIC_RELAXED);
        so_lock(&a->lock);
        if (!a->rung && !a->end && wait) so_cond_wait(&a->bell, &a->lock, wait);
    }
    so_unlock(&a->lock);
    so_streams_close(a->streams);
}
static void app_open(app *a, const char *folder, u64 most) {
    char cache[80], keep[80];
    *a = (app){ .curl = so_curl_new() };
    snprintf(a->folder, sizeof a->folder, "%s", folder);
    snprintf(cache, sizeof cache, "%s/cache", folder);
    snprintf(keep, sizeof keep, "%s/keep", folder);
    so_mutex_init(&a->lock);
    so_cond_init(&a->bell);
    sotto_host host = { 0 };
    so_curl_host(a->curl, &host);
    a->net = so_net_new(&host, app_wake, a);
    so_curl_answers(a->curl, a->net);
    CHECK(!so_streams_open(a->net, cache, keep, most, false, &a->streams));
    so_streams_on_change(a->streams, app_told, a);
    so_thread_start(&a->thread, app_turns, a, "turns", SO_PRIORITY_NORMAL);
}
static void app_close(app *a) {
    so_lock(&a->lock); a->end = true; so_cond_all(&a->bell); so_unlock(&a->lock);
    so_thread_join(&a->thread);
    so_net_free(a->net);
    so_curl_free(a->curl);
    so_cond_free(&a->bell);
    so_mutex_free(&a->lock);
}
static void remove_folder(const char *path) {
    DIR *d = opendir(path);
    char sub[400];
    for (struct dirent *f; d && (f = readdir(d));) if (f->d_name[0] != '.') {
        snprintf(sub, sizeof sub, "%s/%s", path, f->d_name);
        if (unlink(sub)) remove_folder(sub);
    }
    if (d) closedir(d);
    rmdir(path);
}
static u64 folder_bytes(const char *folder, const char *sub) {
    char path[400];
    u64 sum = 0;
    snprintf(path, sizeof path, "%s/%s", folder, sub);
    DIR *d = opendir(path);
    struct stat f;
    for (struct dirent *e; d && (e = readdir(d));) {
        snprintf(path, sizeof path, "%s/%s/%s", folder, sub, e->d_name);
        if (e->d_name[0] != '.' && !stat(path, &f)) sum += (u64)f.st_size;
    }
    if (d) closedir(d);
    return sum;
}

typedef struct wish { char url[400]; } wish;
static char *wish_url(void *user) { so_line l = { 0 }; so_line_add(&l, ((wish *)user)->url); return so_line_take(&l); }
static wish wishes[1024];
static so_stream_from track_of(char kind, u32 number) {
    wish *w = &wishes[number * 128 + (u32)kind];
    char url[60];
    snprintf(url, sizeof url, "http://127.0.0.1:%d/%c/%u", port, kind, number);
    if (strcmp(w->url, url)) snprintf(w->url, sizeof w->url, "%s", url);
    return (so_stream_from){ .name = number * 256 + (u8)kind, .url = wish_url, .user = w };
}
static bool right(ae_io *io, u32 number, u64 at, size_t size) { // reads the range and compares every byte
    static _Thread_local u8 bytes[300000];
    while (size) {
        i64 n = io->read(io->user, at, bytes, SO_MIN(size, sizeof bytes));
        if (n <= 0 || at + (u64)n > SIZE || memcmp(bytes, track[number] + at, (size_t)n)) return false;
        at += (u64)n;
        size -= (size_t)n;
    }
    return true;
}
static bool until_true(bool (*yes)(void *), void *user, int ms) { while (!yes(user)) { if ((ms -= 2) < 0) return false; usleep(2000); } return true; }
static bool all_kept(void *user) {
    app *a = user;
    return so_stream_kept(a->streams, 2 * 256 + 'r', NULL, 0) && so_stream_kept(a->streams, 3 * 256 + 'r', NULL, 0);
}
static bool third_kept(void *user) {
    so_streams *s = ((app *)user)->streams;
    bool yes = so_stream_kept(s, 3 * 256 + 'r', NULL, 0);
    so_stream_state x;
    so_stream_get(s, 3 * 256 + 'r', &x);
    CHECK(!x.kept || (yes && x.done == SIZE && x.size == SIZE && !x.running), "%d %d", yes, x.kept);
    return x.kept;
}

static void *come_back(void *ms) { usleep((unsigned)*(int *)ms * 1000); away = 0; return NULL; }

static void playing(const char *folder) {
    app a;
    ae_io io;
    u8 one[4];
    app_open(&a, folder, 100000000);
    #define ZERO() (asked = 0, sent = 0)
    ZERO();
    so_stream_from f = track_of('r', 0);
    CHECK(!so_stream_io(a.streams, &f, NULL, &io) && io.size == SIZE, "%llu", (unsigned long long)io.size);
    CHECK(right(&io, 0, 0, SIZE) && io.read(io.user, SIZE, one, 4) == 0 && asked == 1, "%d", asked);
    io.close(io.user);
    usleep(50000);
    ZERO();
    double start = so_now();
    CHECK(!so_stream_io(a.streams, &f, NULL, &io) && right(&io, 0, SIZE - 1000, 1000) && right(&io, 0, 5, 1000) && asked == 0); // from the disk this time
    double opened = so_now() - start;
    CHECK(opened < 100, "%g ms", opened);
    io.close(io.user);

    // Slow, 1.6 MB a second: the start, then the end, then a jump. Nothing is loaded twice.
    rate = 1600;
    ZERO();
    f = track_of('r', 1);
    start = so_now();
    CHECK(!so_stream_io(a.streams, &f, NULL, &io) && right(&io, 1, 0, 50000));
    CHECK(right(&io, 1, SIZE - 4000, 4000));
    CHECK(so_now() - start < 700, "%g ms", so_now() - start);
    CHECK(right(&io, 1, 50000, 200000));
    start = so_now();
    CHECK(right(&io, 1, 2000000, 100000));
    CHECK(so_now() - start < 700, "%g ms", so_now() - start);
    rate = 0;
    CHECK(right(&io, 1, 0, SIZE));
    CHECK(asked <= 7 && sent < SIZE + 1600000, "%d requests, %lld bytes", asked, (long long)sent);
    io.close(io.user);

    // Without ranges, and without a length.
    for (int i = 0; i < 2; i++) {
        f = track_of(i ? 'c' : 'n', 4);
        ZERO();
        CHECK(!so_stream_io(a.streams, &f, NULL, &io) && io.size == (i ? AE_UNKNOWN : SIZE));
        CHECK(right(&io, 4, 1500000, 10000) && right(&io, 4, 0, SIZE) && io.read(io.user, SIZE, one, 4) == 0 && asked == 1, "%d", asked);
        io.close(io.user);
        usleep(50000);
        CHECK(!so_stream_io(a.streams, &f, NULL, &io) && io.size == SIZE && right(&io, 4, 0, SIZE) && asked == 1);
        io.close(io.user);
    }

    // The connection is lost, also for a longer time.
    const char *seconds = getenv("AWAY");
    rate = 3000;
    f = track_of('r', 5);
    CHECK(!so_stream_io(a.streams, &f, NULL, &io) && right(&io, 5, 0, 300000));
    away = 1;
    pthread_t back;
    static int ms; ms = seconds ? atoi(seconds) * 1000 : 1500;
    pthread_create(&back, NULL, come_back, &ms);
    CHECK(right(&io, 5, 300000, SIZE - 300000));
    pthread_join(back, NULL);
    rate = 0;
    io.close(io.user);

    // A file that cannot be played reports it.
    f = track_of('4', 6);
    CHECK(so_stream_io(a.streams, &f, NULL, &io) == SOTTO_NOT_FOUND);
    f = track_of('h', 6);
    CHECK(so_stream_io(a.streams, &f, NULL, &io) == SOTTO_SERVER);
    f = track_of('5', 6);
    CHECK(so_stream_io(a.streams, &f, NULL, &io) == SOTTO_SERVER);
    f = track_of('j', 6);
    start = so_now();
    i32 problem = so_stream_io(a.streams, &f, NULL, &io);
    CHECK(problem == SOTTO_SERVER, "%d after %g ms", problem, so_now() - start);

    ZERO();
    f = track_of('k', 6);
    CHECK(so_stream_io(a.streams, &f, NULL, &io) == SOTTO_SIGN_IN && asked == 1);

    // Nothing to do: no wake-ups.
    usleep(100000);
    int turns = __atomic_load_n(&a.turns, __ATOMIC_RELAXED);
    usleep(300000);
    CHECK(__atomic_load_n(&a.turns, __ATOMIC_RELAXED) == turns, "%d", __atomic_load_n(&a.turns, __ATOMIC_RELAXED) - turns);
    app_close(&a);
}

// The token is revoked in the middle of a track. A new one arrives 700 ms later, and the music continues where it was.
static char token_text[8] = "1";
static void renew(void *user) { snprintf(token_text, sizeof token_text, "2"); so_streams_retry(((app *)user)->streams); }
static void new_token(const char *folder) {
    app a;
    ae_io io;
    static const char *const headers[] = { "X-Token", token_text, NULL };
    app_open(&a, folder, 100000000);
    so_stream_from f = track_of('s', 6);
    f.headers = headers;
    rate = 3000;
    ZERO();
    CHECK(!so_stream_io(a.streams, &f, NULL, &io) && right(&io, 6, 0, 300000));
    token = 2;
    double start = so_now();
    so_net_later(a.net, 700, renew, &a);
    CHECK(right(&io, 6, 300000, SIZE - 300000) && so_now() - start > 600);
    CHECK(refused == 1 && sent < SIZE + 500000, "%d refused, %lld bytes", refused, (long long)sent);
    io.close(io.user);
    f = track_of('s', 7); // revoked before the start: this is reported at once
    f.headers = (const char *const[]){ "X-Token", "9", NULL };
    start = so_now();
    CHECK(so_stream_io(a.streams, &f, NULL, &io) == SOTTO_SIGN_IN && so_now() - start < 500);
    rate = 0;
    app_close(&a);
}

typedef struct stopper { ae_io *io; volatile bool stop; double at; } stopper;
static void *stop_soon(void *user) {
    stopper *s = user;
    usleep(60000);
    s->at = so_now();
    if (s->io) s->io->interrupt(s->io->user, 1);
    else __atomic_store_n(&s->stop, true, __ATOMIC_RELAXED);
    return NULL;
}
static void stopping(const char *folder) {
    app a;
    ae_io io;
    u8 bytes[1000];
    app_open(&a, folder, 100000000);
    for (int by_io = 0; by_io < 2; by_io++) {
        stopper s = { 0 };
        so_stream_from f = track_of('r', 6);
        hang = 0;
        CHECK(!so_stream_io(a.streams, &f, &s.stop, &io) && right(&io, 6, 0, 100));
        hang = 1;
        if (by_io) s.io = &io;
        pthread_t t;
        pthread_create(&t, NULL, stop_soon, &s);
        i64 n;
        u64 at = 100;
        while ((n = io.read(io.user, at, bytes, sizeof bytes)) > 0) at += (u64)n;
        pthread_join(t, NULL);
        CHECK(n == -1 && so_now() - s.at < 400, "%lld after %g ms", (long long)n, so_now() - s.at);
        if (by_io) { hang = 0; io.interrupt(io.user, 0); CHECK(right(&io, 6, at, 1000)); }
        io.close(io.user);
    }
    hang = 0;
    app_close(&a);
}

// The server accepts the request and sends nothing. A waiting reader must be released as soon as it is told to stop.
static void silent(const char *folder) {
    app a;
    ae_io io;
    u8 bytes[1000];
    double worst[4] = { 0 };
    for (int round = 0; round < 5; round++) {
        app_open(&a, folder, 100000000);
        hang = 1;
        stopper s = { 0 };
        so_stream_from none = track_of('z', round), some = track_of('r', round);
        pthread_t t;
        pthread_create(&t, NULL, stop_soon, &s); // skipped while it is being opened: there is no ae_io yet
        CHECK(so_stream_io(a.streams, &none, &s.stop, &io) == SOTTO_NO_CONNECTION);
        double now = so_now();
        pthread_join(t, NULL);
        worst[0] = SO_MAX(worst[0], now - s.at);
        hang = 0;
        rate = 2000; // so that not everything has arrived when the server falls silent
        CHECK(!so_stream_io(a.streams, &some, NULL, &io) && right(&io, round, 0, 100));
        hang = 1;
        s = (stopper){ .io = &io };
        pthread_create(&t, NULL, stop_soon, &s); // skipped or stopped while it plays
        i64 n;
        for (u64 at = 100; (n = io.read(io.user, at, bytes, sizeof bytes)) > 0; at += (u64)n) {}
        now = so_now();
        pthread_join(t, NULL);
        CHECK(n == -1);
        worst[1] = SO_MAX(worst[1], now - s.at);
        rate = 0;
        double start = so_now();
        io.close(io.user);
        worst[2] = SO_MAX(worst[2], so_now() - start);
        CHECK(!so_stream_keep(a.streams, &none));
        usleep(30000);
        start = so_now();
        app_close(&a); // while a download waits
        worst[3] = SO_MAX(worst[3], so_now() - start);
        hang = 0;
    }
    for (u32 i = 0; i < 4; i++) CHECK(worst[i] < 50, "%u: %g ms", i, worst[i]);
    if (getenv("TIMES")) fprintf(stderr, "opening %.1f, reading %.1f, closing %.1f, all %.1f ms\n", worst[0], worst[1], worst[2], worst[3]);
}

static void downloads(const char *folder) {
    app a;
    app_open(&a, folder, 100000000);
    so_stream_from two = track_of('r', 2), three = track_of('r', 3);
    so_stream_state state;
    ZERO();
    so_streams_metered(a.streams, true);
    CHECK(!so_stream_keep(a.streams, &two) && !so_stream_keep(a.streams, &three));
    usleep(50000);
    CHECK(asked == 0);
    rate = 2000;
    so_streams_metered(a.streams, false);
    usleep(500000); // about a third of both
    so_stream_get(a.streams, two.name, &state);
    CHECK(state.running && state.done > 100000 && state.done < SIZE &&
        state.size == SIZE, "%llu of %llu", (unsigned long long)state.done, (unsigned long long)state.size);
    app_close(&a);
    CHECK(folder_bytes(folder, "keep") == 0);
    i64 before = sent;
    app_open(&a, folder, 100000000);
    rate = 0;
    CHECK(!so_stream_keep(a.streams, &two) && !so_stream_keep(a.streams, &three));
    CHECK(until_true(all_kept, &a, 5000));
    // What was already there was not loaded again.
    CHECK(before > 300000 && sent < 2 * SIZE + 600000, "%lld and %lld bytes", (long long)before, (long long)(sent - before));
    CHECK(a.told > 2, "%d", a.told);
    char path[200], whole_path[5];
    static u8 whole[SIZE + 1];
    CHECK(so_stream_kept(a.streams, two.name, path, sizeof path) && !so_stream_kept(a.streams, two.name, whole_path, 5));
    // "Not there" and "unknown" are different answers.
    CHECK(so_stream_look(a.streams, two.name) == SOTTO_OK && so_stream_look(a.streams, 12345) == SOTTO_NOT_FOUND);
    CHECK(!chmod(path, 0) && !so_stream_kept(a.streams, two.name, NULL, 0));
    if (geteuid()) CHECK(so_stream_look(a.streams, two.name) == SOTTO_NOT_ALLOWED);
    CHECK(!chmod(path, 0600) && so_stream_look(a.streams, two.name) == SOTTO_OK);
    so_fail_alloc(1);
    i32 poor = so_stream_look(a.streams, two.name);
    so_fail_alloc(0);
    CHECK(poor == SOTTO_NO_MEMORY, "%d", poor);
    int file = open(path, O_RDONLY);
    CHECK(file >= 0 && read(file, whole, sizeof whole) == SIZE && !memcmp(whole, track[2], SIZE));
    close(file);
    ZERO();
    ae_io io;
    CHECK(!so_stream_io(a.streams, &three, NULL, &io) && right(&io, 3, 0, SIZE) && asked == 0);
    so_stream_drop(a.streams, three.name);
    CHECK(!so_stream_kept(a.streams, three.name, NULL, 0) && right(&io, 3, 0, SIZE)); // an open reader is not affected
    io.close(io.user);
    // The next track is loaded after the current one, as fast as possible.
    rate = 6000;
    ZERO();
    so_stream_from f = track_of('r', 7);
    CHECK(!so_stream_io(a.streams, &f, NULL, &io));
    so_stream_prefetch(a.streams, &three);
    usleep(100000);
    CHECK(asked == 1, "%d", asked);
    CHECK(right(&io, 7, 0, SIZE));
    rate = 0;
    usleep(300000);
    CHECK(asked == 2, "%d", asked);
    ae_io next;
    away = 1;
    CHECK(!so_stream_io(a.streams, &three, NULL, &next) && right(&next, 3, 0, SIZE)); // needs no connection any more
    away = 0;
    next.close(next.user);
    io.close(io.user);
    app_close(&a);
    // A limit of 7 MB has room for two of them.
    app_open(&a, folder, 7000000);
    usleep(200000);
    CHECK(folder_bytes(folder, "cache") <= 7000000 && folder_bytes(folder, "cache") >= SIZE, "%llu", (unsigned long long)folder_bytes(folder, "cache"));
    CHECK(so_stream_kept(a.streams, two.name, NULL, 0));
    app_close(&a);
}

static void full_disk(const char *folder) { // for a while no file may be longer than 1 MB
    app a;
    ae_io io;
    struct rlimit all, small;
    app_open(&a, folder, 100000000);
    so_stream_from two = track_of('r', 2), three = track_of('r', 3);
    getrlimit(RLIMIT_FSIZE, &all);
    small = all;
    small.rlim_cur = 1000000;
    setrlimit(RLIMIT_FSIZE, &small);
    CHECK(!so_stream_io(a.streams, &two, NULL, &io) && right(&io, 2, 0, SIZE) && right(&io, 2, 0, SIZE)); // the rest is in memory
    CHECK(!so_stream_keep(a.streams, &three));
    so_stream_state state = { 0 };
    for (int i = 0; i < 500 && !state.problem; i++) { usleep(10000); so_stream_get(a.streams, three.name, &state); }
    CHECK(state.problem == SOTTO_NO_SPACE && !so_stream_kept(a.streams, three.name, NULL, 0), "%d", state.problem);
    setrlimit(RLIMIT_FSIZE, &all);
    so_streams_retry(a.streams);
    CHECK(until_true(third_kept, &a, 5000));
    io.close(io.user);
    CHECK(!so_stream_io(a.streams, &three, NULL, &io) && right(&io, 3, 0, SIZE));
    io.close(io.user);
    app_close(&a);
}

static void after_open(const char *folder) { // `stop` belongs to the caller of open, and may be reused for something else afterwards
    app a;
    ae_io io;
    bool enough = false;
    app_open(&a, folder, 100000000);
    so_stream_from f = track_of('r', 5);
    CHECK(!so_stream_io(a.streams, &f, &enough, &io));
    so_stream_opened(&io);
    enough = true;
    CHECK(right(&io, 5, 0, SIZE));
    io.interrupt(io.user, 1);
    u8 byte;
    CHECK(io.read(io.user, 0, &byte, 1) < 0);
    io.interrupt(io.user, 0);
    CHECK(io.read(io.user, 0, &byte, 1) == 1);
    io.close(io.user);
    app_close(&a);
}

// Two threads wake the thread of so_net_turn at the same time, and the first one is the last to record which call it
// asked for. Closing must cancel the call of the other one too.
static _Atomic int pokes, poked;
static void first_waits(void) { if (!pokes++) { poked = 1; while (poked != 2) usleep(100); } }
static void *is_metered(void *user) { so_streams_metered(user, true); return NULL; }
static void two_pokes(const char *folder) {
    char cache[80], keep[80];
    snprintf(cache, sizeof cache, "%s/cache", folder);
    snprintf(keep, sizeof keep, "%s/keep", folder);
    so_net *own = so_net_new(&(sotto_host){ 0 }, NULL, NULL);
    so_streams *s;
    CHECK(!so_streams_open(own, cache, keep, 1000, false, &s));
    while (!so_net_turn(own)) {}
    usleep(20000);
    while (!so_net_turn(own)) {}
    so_stream_test_poke = first_waits;
    pthread_t first;
    pthread_create(&first, NULL, is_metered, s);
    while (!poked) usleep(100);
    so_net_turn(own); // the call that the first one asked for
    so_streams_metered(s, false);
    poked = 2;
    pthread_join(first, NULL);
    so_stream_test_poke = NULL;
    so_streams_close(s);
    CHECK(so_net_turn(own) == -1);
    so_net_free(own);
}

// Another thread asks for a call in the same turn in which the timer runs, just before it. Closing must cancel that
// call too, whoever asks again after the timer.
static void never(void *user, const sotto_request *r) { (void)user; (void)r; }
static void nobody(void *user, u64 name) { (void)user; (void)name; }
static void other_asks(void *user) { pthread_t t; pthread_create(&t, NULL, is_metered, user); pthread_join(t, NULL); }
static void *asks_often(void *user) { for (int i = 0; i < 30; i++) so_streams_metered(user, false); return NULL; }
static void poke_and_timer(const char *folder) {
    char cache[80], keep[80];
    snprintf(cache, sizeof cache, "%s/cache", folder);
    snprintf(keep, sizeof keep, "%s/keep", folder);
    so_test_still = true; // the clock moves only when the test moves it
    for (u32 round = 0; round < 300; round++) {
        so_net *own = so_net_new(&(sotto_host){ .http = never }, NULL, NULL);
        so_streams *s;
        so_stream_from f = track_of('r', 5);
        pthread_t t[3];
        CHECK(!so_streams_open(own, cache, keep, 100000000, true, &s));
        so_streams_on_change(s, nobody, NULL);
        CHECK(!so_stream_keep(s, &f));
        i32 wait = 0;
        for (u32 i = 0; i < 2000 && !wait; i++) if (!(wait = so_net_turn(own) / 100)) usleep(100); // until it loads and only the timer is waiting
        CHECK(wait == 5, "%d", wait);
        if (round < 20) so_net_later(own, 500, other_asks, s); // the newest is called first
        so_test_skip += 501;
        if (round >= 20) for (u32 i = 0; i < 3; i++) pthread_create(&t[i], NULL, asks_often, s);
        so_net_turn(own);
        if (round >= 20) for (u32 i = 0; i < 3; i++) pthread_join(t[i], NULL);
        so_streams_metered(s, false);
        so_streams_close(s);
        CHECK(so_net_turn(own) == -1); // no call that refers to s may be left
        so_net_free(own);
    }
    so_test_still = false;
    so_test_skip = 0;
}

static void endless(const char *folder) { // a track of 5 KB that never ends, or that claims to be a terabyte: it must fill neither the disk nor the memory
    app a;
    ae_io io;
    app_open(&a, folder, 100000000);
    so_stream_test_k = 16; // 1 MB instead of 64
    for (u32 i = 0; i < 2; i++) {
        so_stream_from f = track_of("et"[i], 1);
        f.size = 5000;
        sent = 0;
        i32 problem = so_stream_io(a.streams, &f, NULL, &io);
        static u8 bytes[65536];
        u64 at = 0;
        i64 n = 1;
        if (!problem) while ((n = io.read(io.user, at, bytes, sizeof bytes)) > 0) { at += (u64)n; CHECK(at <= 1 << 20); }
        CHECK(problem == SOTTO_BAD_FILE || n < 0, "%d, %lld", problem, (long long)n);
        CHECK(folder_bytes(folder, "cache") <= 1 << 20 && sent < 100000000, "%llu bytes", (unsigned long long)folder_bytes(folder, "cache"));
        if (!problem) io.close(io.user);
        CHECK(!so_stream_keep(a.streams, &f));
        so_stream_state state = { 0 };
        for (int k = 0; k < 2000 && !state.problem; k++) { usleep(10000); so_stream_get(a.streams, f.name, &state); }
        CHECK(state.problem == SOTTO_BAD_FILE && !so_stream_kept(a.streams, f.name, NULL, 0), "%d", state.problem);
        so_stream_drop(a.streams, f.name);
    }
    so_stream_test_k = 1024;
    app_close(&a);
}

typedef struct crowd { app *a; u32 number; } crowd;
static void *listens(void *user) {
    crowd *c = user;
    u32 seed = c->number * 7919 + 1;
    for (int turn = 0; turn < 6; turn++) {
        ae_io io;
        u32 number = seed % 3;
        so_stream_from f = track_of(turn % 3 == 2 ? 'n' : 'r', number);
        i32 problem = so_stream_io(c->a->streams, &f, NULL, &io);
        CHECK(!problem, "%d", problem);
        if (problem) continue;
        for (int i = 0; i < 30; i++) {
            seed = seed * 1103515245 + 12345;
            u32 at = (seed >> 4) % (SIZE - 70000), size = (seed >> 9) % 60000 + 1;
            CHECK(right(&io, number, at, size), "track %u at %u", number, at);
        }
        io.close(io.user);
        if (c->number == 0) { if (turn % 2) so_stream_keep(c->a->streams, &f); else so_stream_drop(c->a->streams, f.name); }
        if (c->number == 1) so_stream_prefetch(c->a->streams, &f);
    }
    return NULL;
}
static void crowded(const char *folder) { // many threads, for the thread sanitizer
    app a;
    pthread_t t[6];
    crowd c[6];
    app_open(&a, folder, 5000000);
    rate = 20000;
    for (u32 i = 0; i < 6; i++) { c[i] = (crowd){ &a, i }; pthread_create(&t[i], NULL, listens, &c[i]); }
    for (u32 i = 0; i < 6; i++) pthread_join(t[i], NULL);
    rate = 0;
    app_close(&a);
}

static int live(const char *folder, const char *url, const char *path) {
    wish w;
    app a;
    ae_io io;
    size_t size = 0;
    u8 *whole = malloc(1 << 28), *part = malloc(1 << 28);
    if (!whole || !part) return 1;
    FILE *f = strcmp(path, "-") ? fopen(path, "rb") : NULL;
    if (f) { size = fread(whole, 1, 1 << 28, f); fclose(f); }
    snprintf(w.url, sizeof w.url, "%s", url);
    app_open(&a, folder, 1ull << 30);
    so_stream_from from = { .name = 1, .url = wish_url, .user = &w };
    double start = so_now();
    i32 problem = so_stream_io(a.streams, &from, NULL, &io);
    CHECK(!problem, "%d", problem);
    if (!problem) {
        u64 at = 0;
        i64 n;
        double first = 0;
        bool known = io.size != AE_UNKNOWN;
        u32 x = 12345;
        for (int i = 0; f && known && i < 12; i++) { // jumps before the file is complete
            x = x * 1664525 + 1013904223;
            at = x % (size - 5000);
            n = io.read(io.user, at, part, 5000);
            CHECK(n > 0 && !memcmp(part, whole + at, (size_t)n), "at %llu", (unsigned long long)at);
        }
        for (at = 0; (n = io.read(io.user, at, part + at, (1 << 28) - at)) > 0; at += (u64)n) if (!first) first = so_now() - start;
        CHECK(n == 0 && (!f || (at == size && !memcmp(part, whole, size))), "%lld, %llu of %zu", (long long)n, (unsigned long long)at, size);
        printf("%s, %llu bytes, the first after %.1f ms, all after %.1f ms\n", known ? "length told" : "length not told", (unsigned long long)at, first,
            so_now() - start);
        io.close(io.user);
        usleep(100000);
        start = so_now();
        problem = so_stream_io(a.streams, &from, NULL, &io);
        CHECK(!problem && io.size == at && io.read(io.user, at - 1000, whole, 1000) == 1000 && !memcmp(whole, part + at - 1000, 1000));
        printf("again: %.2f ms\n", so_now() - start);
        if (!problem) io.close(io.user);
    }
    app_close(&a);
    free(whole);
    free(part);
    return test_end("stream live");
}

// Without a server and without threads: the test gives the answers itself.
typedef struct request { u64 id; unsigned long long from; bool open; } request;
static request requests[100];
static u32 request_count;
static so_net *hand_net;
static so_streams *hand;
static void hand_http(void *user, const sotto_request *r) {
    (void)user;
    request *a = &requests[request_count++ % 100];
    *a = (request){ r->id, 0, true };
    sscanf(so_header(r->headers, "Range"), "bytes=%llu", &a->from);
}
static void hand_cancel(void *user, uint64_t id) { (void)user; for (u32 i = 0; i < 100; i++) if (requests[i].id == id) requests[i].open = false; }
static char *hand_url(void *user) { (void)user; return strdup("http://x/1"); }
static so_stream_from hand_from(u64 name) { return (so_stream_from){ .name = name, .url = hand_url }; }
static void hand_turns(u32 n) { while (n--) { so_net_turn(hand_net); usleep(1000); } }
static void hand_answer(u32 i, u32 status, const char *length, size_t size, i32 problem) {
    static u8 zeros[4000000];
    if (!requests[i].open) return;
    requests[i].open = problem > 0; // 1: the answer is not over
    so_net_head(hand_net, requests[i].id, status,
        (const char *const[]){ "Content-Type", "audio/flac", "ETag", "\"1\"", length ? "Content-Length" : "Connection", length ? length : "close", NULL });
    so_net_body(hand_net, requests[i].id, zeros, size);
    if (problem < 1) so_net_done(hand_net, requests[i].id, problem);
}
static so_stream_disk racing;
static u32 armed;
static i32 race_rename(void *user, const char *from, const char *to) { // while a file is moved to its final place, its download is dropped and requested again
    i32 r = so_system_stream_disk.rename(user, from, to);
    if (armed && strstr(to, "/keep/")) { so_stream_from f = hand_from(armed); so_stream_drop(hand, armed); so_stream_keep(hand, &f); armed = 0; }
    return r;
}
static void by_hand(const char *folder) {
    char cache[300], keep[300];
    snprintf(cache, sizeof cache, "%s/cache", folder);
    snprintf(keep, sizeof keep, "%s/keep", folder);
    sotto_host h = { .http = hand_http, .http_cancel = hand_cancel };
    racing = so_system_stream_disk;
    racing.rename = race_rename;
    CHECK(!mkdir(cache, 0700) && !mkdir(keep, 0700));
    hand_net = so_net_new(&h, NULL, NULL);
    CHECK(hand_net && !so_streams_open_on(&racing, hand_net, cache, keep, 1000000, false, &hand));
    so_stream_state is;
    // A new token arrives while the refusal of the old one is still under way.
    so_stream_from f = hand_from(1);
    so_stream_keep(hand, &f);
    hand_turns(5);
    so_streams_retry(hand);
    hand_turns(5);
    hand_answer(0, 401, "0", 0, 0);
    hand_turns(5);
    so_stream_get(hand, 1, &is);
    CHECK(is.problem != SOTTO_SIGN_IN, "%d", is.problem);
    for (u32 i = 0; i < 20 && request_count < 2; i++) { so_test_skip += 60000; hand_turns(3); }
    CHECK(request_count > 1, "nothing was asked with the new token");
    for (u32 i = 0; i < request_count; i++) hand_answer(i, 200, "1000", 1000, 0);
    hand_turns(50);
    CHECK(so_stream_kept(hand, 1, NULL, 0));
    // The answer has no length, the size is known, and the answer ends too early: it is requested again. When the
    // second answer has the same length, that is accepted as the real size.
    for (u32 again = 0; again < 2; again++) {
        u32 first = request_count;
        f = hand_from(2 + again);
        f.size = 1000000;
        so_stream_keep(hand, &f);
        hand_turns(5);
        hand_answer(first, 200, NULL, 100000, 0);
        hand_turns(50);
        CHECK(!so_stream_kept(hand, f.name, NULL, 0), "a part of the file counts as the file");
        for (u32 i = 0; i < 20 && request_count == first + 1; i++) { so_test_skip += 60000; hand_turns(3); }
        size_t size = again ? 100000 : 1000000;
        CHECK(request_count > first + 1);
        for (u32 i = first + 1; i < request_count; i++) hand_answer(i, 200, NULL, size, 0);
        hand_turns(100);
        so_stream_get(hand, f.name, &is);
        CHECK(is.kept && is.size == size, "kept %d, %llu bytes", is.kept, (unsigned long long)is.size);
        so_stream_drop(hand, f.name);
    }
    // A download is dropped and requested again just as its file is moved to its final place. It must be there in the
    // end.
    u32 first = request_count;
    armed = 5;
    f = hand_from(5);
    so_stream_keep(hand, &f);
    for (u32 i = 0; i < 100; i++) { for (u32 k = first; k < request_count; k++) hand_answer(k, 200, "100000", 100000, 0); hand_turns(1); }
    CHECK(!armed && so_stream_kept(hand, 5, NULL, 0) && so_stream_look(hand, 5) == SOTTO_OK);
    // The file on the server was replaced: the old copy is deleted, and the next request gets the new one.
    first = request_count;
    so_stream_stale(hand, 5);
    CHECK(!so_stream_kept(hand, 5, NULL, 0));
    so_stream_keep(hand, &f);
    for (u32 i = 0; i < 100; i++) { for (u32 k = first; k < request_count; k++) hand_answer(k, 200, "200000", 200000, 0); hand_turns(1); }
    so_stream_get(hand, 5, &is);
    CHECK(is.kept && is.size == 200000 && request_count == first + 1, "kept %d, %llu bytes, asked %u times", is.kept, (unsigned long long)is.size,
        request_count - first);
    // Played tracks stay in a small cache, even while a large download is half done.
    first = request_count;
    f = hand_from(6);
    so_stream_prefetch(hand, &f);
    hand_turns(5);
    hand_answer(first, 200, "600000", 600000, 0);
    hand_turns(50);
    f = hand_from(7);
    so_stream_keep(hand, &f);
    hand_turns(5);
    hand_answer(first + 1, 200, "4000000", 3000000, 1);
    hand_turns(50);
    so_streams_close(hand);
    so_streams_open_on(&racing, hand_net, cache, keep, 1000000, false, &hand);
    so_stream_keep(hand, &f);
    hand_turns(50);
    CHECK(so_stream_look(hand, 7) == SOTTO_NOT_FOUND);
    CHECK(folder_bytes(folder, "cache") > 3600000, "%llu: a download that is not finished put out what was heard",
        (unsigned long long)folder_bytes(folder, "cache"));
    so_streams_close(hand);
    // The server is away, and somebody presses play while an older request is still open. When that one fails, it says
    // nothing about the server now. When a newer one fails, the others need not wait.
    CHECK(!so_streams_open_on(&racing, hand_net, cache, keep, 1000000, true, &hand));
    so_streams_connected(hand, false);
    ae_io io;
    first = request_count;
    f = hand_from(8);
    CHECK(so_stream_io(hand, &f, NULL, &io) == SO_STREAM_NOT_YET);
    hand_turns(5);
    so_streams_ask(hand);
    CHECK(request_count == first + 1 && requests[first].open);
    requests[first].open = false;
    so_net_done(hand_net, requests[first].id, SOTTO_NO_CONNECTION);
    hand_turns(5);
    CHECK(so_stream_io(hand, &f, NULL, &io) == SO_STREAM_NOT_YET);
    so_test_skip += 1000;
    hand_turns(5);
    CHECK(request_count == first + 2 && requests[first + 1].open);
    requests[first + 1].open = false;
    so_net_done(hand_net, requests[first + 1].id, SOTTO_NO_CONNECTION);
    hand_turns(5);
    CHECK(so_stream_io(hand, &f, NULL, &io) == SOTTO_NO_CONNECTION);
    so_streams_close(hand);
    so_net_free(hand_net);
    so_test_skip = 0;
}

static int here(const char *base) {
    u32 x = 1;
    for (u32 i = 0; i < 8; i++) { track[i] = malloc(SIZE); for (u32 k = 0; k < SIZE; k++) { x = x * 1664525 + 1013904223; track[i][k] = (u8)(x >> 24); } }
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t size = sizeof at;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!bind(listener, (struct sockaddr *)&at, size) && !listen(listener, 64) && !getsockname(listener, (struct sockaddr *)&at, &size));
    port = ntohs(at.sin_port);
    pthread_t server;
    pthread_create(&server, NULL, serve, NULL);
    char folder[64];
    void (*const tests[])(const char *) = { playing, new_token, stopping, silent, downloads, full_disk, endless, after_open, two_pokes, poke_and_timer,
        crowded, by_hand };
    for (u32 i = 0; i < SO_LEN(tests); i++) { snprintf(folder, sizeof folder, "%s/%u", base, i); mkdir(folder, 0700); tests[i](folder); }
    every_input("stream", 300, 600, sim_run); // the simulator aborts when something is wrong
    shutdown(listener, SHUT_RDWR);
    close(listener);
    pthread_join(server, NULL);
    for (u32 i = 0; i < 8; i++) free(track[i]);
    return test_end("stream");
}

static pid_t child;
static void pass_on(int number) { if (child > 0) kill(child, number); }
int main(int count, char **args) {
    signal(SIGPIPE, SIG_IGN); // for the server
    signal(SIGXFSZ, SIG_IGN); // for full_disk
    char base[] = "/tmp/sotto-stream-XXXXXX";
    if (!mkdtemp(base)) return 1;
    static const int ends[] = { SIGINT, SIGTERM, SIGHUP };
    for (u32 i = 0; i < SO_LEN(ends); i++) signal(ends[i], pass_on);
    child = fork(); // this process only waits, so that the folder is deleted even when the tests crash or are stopped
    if (!child) {
        for (u32 i = 0; i < SO_LEN(ends); i++) signal(ends[i], SIG_DFL);
        return count > 3 && !strcmp(args[1], "live") ? live(base, args[2], args[3]) : here(base);
    }
    int status = 1 << 8;
    while (child > 0 && waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    remove_folder(base);
    if (WIFSIGNALED(status)) fprintf(stderr, "stream: ended by signal %d\n", WTERMSIG(status));
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
