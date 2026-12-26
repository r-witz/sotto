// A small Navidrome inside the test. The host of the library passes every request to it, and it answers from a thread,
// or from fake_step in manual mode. It has 6 albums of 5 tracks, one playlist, covers and lyrics; all names contain
// "Far". It can be slow, fail or never answer, and it records what it is told.
#ifndef FAKE_SERVER_H
#define FAKE_SERVER_H
#include "world.h"

enum { FAR_ALBUMS = 6, FAR_EACH = 5, FAR_TRACKS = FAR_ALBUMS * FAR_EACH };
// from, to: the range of a track, which is sent in pieces
typedef struct fake_ask { u64 id; double due; char call[40]; char *with; i64 from, to; bool ranged, begun; } fake_ask;
typedef struct fake {
    so_mutex lock; so_cond more; so_thread thread;
    sotto *s;
    fake_ask *asks; u32 count, room;
    u32 slow;                       // longest delay of an answer, in ms
    u32 failing;                    // percentage of requests that get no connection
    bool strange;                   // these fail because the certificate is not trusted, which is not tried again
    u32 spoils, spoil;              // this many of the next answers are bad, and in which way: see bad_answer
    bool list_gone;                 // its playlist was deleted
    u32 lists_made, lists_deleted, lists_changed; // how many times each
    bool garbled;                   // a byte of some answer was changed, so names may be wrong
    u32 asked, plays[FAR_TRACKS], other_plays, stars, other_stars, streams; // other: ids that are not its own
    bool liked[FAR_TRACKS], quit;
    u64 chance;
    flac out, picture;
    char secret[1000];              // stands for a keychain
} fake;
// Does not use so_reserve, which fails when a test makes allocations of the library fail.
static inline void fake_room(fake *k) { if (k->count == k->room && !(k->asks = realloc(k->asks, (k->room = k->room * 2 + 16) * sizeof *k->asks))) abort(); }
static inline u32 far_colour(u32 album) { return colour_of(500 + album); }
static inline u32 fake_any(fake *k, u32 n) { k->chance = k->chance * 6364136223846793005u + 1442695040888963407u; return (u32)((k->chance >> 33) % n); }

static inline void fake_add(fake *k, const char *format, ...) __attribute__((format(printf, 2, 3)));
static inline void fake_add(fake *k, const char *format, ...) {
    char t[2000];
    va_list v;
    va_start(v, format);
    int n = vsnprintf(t, sizeof t, format, v);
    va_end(v);
    if (n < 0 || n >= (int)sizeof t) abort();
    flac_put(&k->out, t, (size_t)n);
}
static inline i64 fake_number(const char *with, const char *name, i64 other) {
    char key[40];
    snprintf(key, sizeof key, "&%s=", name);
    const char *p = strstr(with, key);
    return p ? atoll(p + strlen(key)) : other;
}
static inline void fake_song(fake *k, u32 i) {
    fake_add(k,
        "{\"id\":\"s%u\",\"title\":\"Far %u\",\"album\":\"Far album %u\",\"albumId\":\"a%u\",\"artist\":\"Far artist %u\",\"artistId\":\"r%u\",\"track\":%u,\"year\":2001,\"duration\":2,"
        "\"bitRate\":900,\"samplingRate\":48000,\"bitDepth\":16,\"channelCount\":2,\"size\":%u,\"suffix\":\"flac\",\"contentType\":\"audio/flac\",\"coverArt\":\"c%u\"%s}",
        i, i, i / FAR_EACH, i / FAR_EACH, i / FAR_EACH / 2, i / FAR_EACH / 2, i % FAR_EACH + 1, 5000 + i, i / FAR_EACH,
        k->liked[i] ? ",\"starred\":\"2026-01-01T00:00:00Z\"" : "");
}
// Marks the tracks named in "&id=s7&id=s8". Any other id counts as one that is not from this server.
static inline void fake_told(const char *with, u32 *each, bool *set, bool value, u32 *other) {
    for (const char *p = with; (p = strstr(p, "&id=")); ) {
        p += 4;
        u32 i = *p == 's' ? (u32)atoi(p + 1) : FAR_TRACKS;
        if (i >= FAR_TRACKS) ++*other;
        else if (each) each[i]++;
        else set[i] = value;
    }
}
// How servers, and whatever stands before them, go wrong. Returns true when this was the whole answer. Otherwise the
// body is sent as it is now, perhaps shortened.
enum { BAD_CUT = 1, BAD_LOST, BAD_BYTE, BAD_500, BAD_401, BAD_LOGIN, BAD_ELSEWHERE, BAD_LOOP, BAD_EMPTY, BAD_WHOLE, BAD_WAYS, BAD_PAGE };
static inline bool bad_answer(fake *k, const fake_ask *a, u8 *body, size_t *size, i32 *problem) {
    static const char page[] = "<html><body>502 Bad Gateway</body></html>",
                      login[] = "{\"subsonic-response\":{\"status\":\"failed\",\"version\":\"1.16.1\",\"error\":{\"code\":40,\"message\":\"no\"}}}";
    static const char *const html[] = { "Content-Type", "text/html", "Content-Length", "41", NULL }, *const none[] = { NULL };
    if (!k->spoils) return false;
    k->spoils--;
    switch (k->spoil) {
    case BAD_CUT: *size /= 2; return false;
    case BAD_LOST: *size /= 2; *problem = SOTTO_NO_CONNECTION; return false;
    case BAD_BYTE: if (*size) { body[fake_any(k, (u32)*size)] ^= (u8)(1u << fake_any(k, 8)); k->garbled = true; } return false;
    case BAD_500: case BAD_401: sotto_http_head(k->s, a->id, k->spoil == BAD_500 ? 502 : 401, html); sotto_http_body(k->s, a->id, page, sizeof page - 1); break;
    case BAD_PAGE: sotto_http_head(k->s, a->id, 200, html); sotto_http_body(k->s, a->id, page, sizeof page - 1); break;
    case BAD_LOGIN: sotto_http_head(k->s, a->id, 200, none); sotto_http_body(k->s, a->id, login, sizeof login - 1); break;
    case BAD_ELSEWHERE: case BAD_LOOP: {
        char place[2200];
        snprintf(place, sizeof place, "%s/rest/%s?%.1900s", k->spoil == BAD_LOOP ? "" : "http://elsewhere.invalid", a->call, a->with + 1);
        sotto_http_head(k->s, a->id, 302, (const char *[]){ "Location", place, NULL });
        break;
    }
    case BAD_EMPTY: sotto_http_head(k->s, a->id, 200, none); break;
    default: return false;
    }
    sotto_http_done(k->s, a->id, SOTTO_OK);
    return true;
}
// Sends the next piece of a track and queues the rest. A slow server delays each piece.
static inline void fake_stream(fake *k, fake_ask *a) {
    static flac music = { .rate = 48000 };
    char title[30], length[30], range[80];
    const char *id = strstr(a->with, "&id=s");
    u32 i = id ? (u32)atoi(id + 5) : 0;
    so_lock(&k->lock);
    k->streams++;
    snprintf(title, sizeof title, "TITLE=Far %u", i);
    flac_make(&music, (const char *[]){ title, NULL }, NULL, 0, 2);
    i64 size = (i64)music.size;
    if (!a->begun) { if (a->to < 0 || a->to >= size) a->to = size - 1; if (a->from > a->to) a->from = a->to; }
    i64 n = SO_MIN(a->to + 1 - a->from, size / 4 + 1);
    u8 *piece = malloc((size_t)n + 1);
    memcpy(piece, music.at + a->from, (size_t)n);
    bool failing = k->failing && fake_any(k, 100) < k->failing;
    u32 late = k->slow ? fake_any(k, k->slow) : 0;
    sotto *s = k->s;
    so_unlock(&k->lock);
    snprintf(length, sizeof length, "%lld", (long long)(a->to + 1 - a->from));
    snprintf(range, sizeof range, "bytes %lld-%lld/%lld", (long long)a->from, (long long)a->to, (long long)size);
    const char *headers[] = { "Content-Type", "audio/flac", "Content-Length", length, "Accept-Ranges", "bytes", a->ranged ? "Content-Range" : NULL, range,
        NULL };
    if (failing) { sotto_http_done(s, a->id, SOTTO_NO_CONNECTION); free(piece); return; }
    size_t some = (size_t)n;
    i32 problem = SOTTO_OK;
    // this server does not support ranges
    if (k->spoils && k->spoil == BAD_WHOLE && !a->begun && a->ranged) { a->ranged = false; a->from = 0; a->to = size - 1; k->spoils--; }
    else if (k->spoils && (!a->begun || k->spoil <= BAD_BYTE)) { if (bad_answer(k, a, piece, &some, &problem)) { free(piece); return; } }
    if (!a->ranged && !a->begun && a->from == 0) {
        snprintf(length, sizeof length, "%lld", (long long)size);
        some = SO_MIN(some, music.size);
        memcpy(piece, music.at, some);
        headers[6] = NULL;
    }
    if (!a->begun) sotto_http_head(s, a->id, a->ranged ? 206 : 200, headers);
    sotto_http_body(s, a->id, piece, some);
    free(piece);
    if (some < (size_t)n) { sotto_http_done(s, a->id, problem); return; } // cut short
    a->begun = true;
    a->from += n;
    if (a->from > a->to) { sotto_http_done(s, a->id, SOTTO_OK); return; }
    a->due = so_now() + late;
    so_lock(&k->lock);
    fake_room(k);
    k->asks[k->count++] = *a;
    a->with = NULL; // the text belongs to the new entry now
    so_unlock(&k->lock);
}
static inline void fake_answer(fake *k, fake_ask *a) { // the lock is held only while the answer is built
    static const char *const text[] = { "Content-Type", "application/json", NULL }, *const png[] = { "Content-Type", "image/png", NULL };
    const char *const *headers = text;
    if (getenv("SHOW")) { const char *id = strstr(a->with, "&f=json"); fprintf(stderr, "    asked: %s %.80s\n", a->call, id ? id + 7 : ""); }
    if (!strcmp(a->call, "stream")) { fake_stream(k, a); return; }
    so_lock(&k->lock);
    k->out.size = 0;
    const char *w = a->with;
    u32 failing = k->failing && fake_any(k, 100) < k->failing;
    if (!strcmp(a->call, "getCoverArt")) {
        const char *id = strstr(w, "&id=c");
        png_make(&k->picture, 60, far_colour(id ? (u32)atoi(id + 5) : 99));
        flac_put(&k->out, k->picture.at, k->picture.size);
        headers = png;
    } else {
        fake_add(k, "{\"subsonic-response\":{\"status\":\"ok\",\"version\":\"1.16.1\",\"type\":\"navidrome\",\"openSubsonic\":true");
        if (!strcmp(a->call, "getScanStatus"))
            fake_add(k, ",\"scanStatus\":{\"scanning\":false,\"count\":%u,\"folderCount\":1,\"lastScan\":\"2026-01-01T00:00:00Z\"}", FAR_TRACKS);
        else if (!strcmp(a->call, "getPlaylists"))
            fake_add(k, ",\"playlists\":{\"playlist\":[%s]}",
                k->list_gone ? "" : "{\"id\":\"p1\",\"name\":\"Far list\",\"changed\":\"2026-01-01T00:00:00Z\",\"songCount\":3}");
        else if (!strcmp(a->call, "deletePlaylist")) {
            const char *id = strstr(w, "&id=p1");
            k->list_gone |= id && (!id[6] || id[6] == '&');
            k->lists_deleted++;
        } else if (!strcmp(a->call, "getPlaylist")) {
            fake_add(k, ",\"playlist\":{\"id\":\"p1\",\"name\":\"Far list\",\"entry\":[");
            for (u32 i = 0; i < 3; i++) {
                if (i) fake_add(k, ",");
                fake_song(k, i * 7);
            }
            fake_add(k, "]}");
        } else if (!strcmp(a->call, "updatePlaylist")) k->lists_changed++;
        else if (!strcmp(a->call, "createPlaylist"))
            if (strstr(w, "playlistId=")) k->lists_changed++;
            else fake_add(k, ",\"playlist\":{\"id\":\"p%u\",\"name\":\"x\"}", 100 + ++k->lists_made);
        else if (!strcmp(a->call, "getStarred2")) {
            bool any = false;
            fake_add(k, ",\"starred2\":{\"song\":[");
            for (u32 i = 0; i < FAR_TRACKS; i++) if (k->liked[i]) { if (any) fake_add(k, ","); fake_song(k, i); any = true; }
            fake_add(k, "]}");
        } else if (!strcmp(a->call, "getAlbumList2")) {
            i64 from = fake_number(w, "offset", 0), to = SO_MIN(from + fake_number(w, "size", 10), (i64)FAR_ALBUMS);
            fake_add(k, ",\"albumList2\":{\"album\":[");
            for (i64 i = from; i < to; i++)
                fake_add(k, "%s{\"id\":\"a%d\",\"name\":\"Far album %d\",\"coverArt\":\"c%d\",\"created\":\"2025-01-01T00:00:00Z\"}", i > from ? "," : "",
                    (int)i, (int)i, (int)i);
            fake_add(k, "]}");
        } else if (!strcmp(a->call, "search3") || !strcmp(a->call, "getAlbum")) {
            const char *id = strstr(w, "&id=a");
            bool one = !strcmp(a->call, "getAlbum");
            i64 from = one ? (id ? atoi(id + 5) : 0) * FAR_EACH : fake_number(w, "songOffset", 0),
                to = SO_MIN(from + (one ? FAR_EACH : fake_number(w, "songCount", 20)), (i64)FAR_TRACKS);
            fake_add(k, one ? ",\"album\":{\"song\":[" : ",\"searchResult3\":{\"song\":[");
            for (i64 i = from; i < to; i++) { if (i > from) fake_add(k, ","); fake_song(k, (u32)i); }
            fake_add(k, "]}");
        } else if (!strcmp(a->call, "getLyricsBySongId"))
            fake_add(k, ",\"lyricsList\":{\"structuredLyrics\":[{\"synced\":true,\"line\":[{\"start\":500,\"value\":\"Far words\"}]}]}");
        else if (!strcmp(a->call, "scrobble") && strstr(w, "&submission=true")) fake_told(w, k->plays, NULL, false, &k->other_plays);
        else if (!strcmp(a->call, "star") || !strcmp(a->call, "unstar")) {
            k->stars++;
            fake_told(w, NULL, k->liked, !strcmp(a->call, "star"), &k->other_stars);
        }
        fake_add(k, "}}");
    }
    size_t size = k->out.size, half = size / 2;
    u8 *body = malloc(size);
    memcpy(body, k->out.at, size);
    sotto *s = k->s;
    so_unlock(&k->lock);
    i32 problem = SOTTO_OK;
    if (!failing && bad_answer(k, a, body, &size, &problem)) { free(body); return; }
    half = SO_MIN(half, size);
    if (!failing) { sotto_http_head(s, a->id, 200, headers); sotto_http_body(s, a->id, body, half); sotto_http_body(s, a->id, body + half, size - half); }
    sotto_http_done(s, a->id, failing ? k->strange ? SOTTO_NOT_TRUSTED : SOTTO_NO_CONNECTION : problem);
    free(body);
}
// Manual mode: reads a piece of a track at once.
static inline i64 fake_now(void *user, const sotto_request *r, void *buffer, size_t size) {
    fake *k = ((front *)user)->fake;
    static flac music = { .rate = 48000 };
    const char *id = strstr(r->url, "&id=s"), *range = NULL;
    char title[30];
    long long from = 0, to = -1;
    for (const char *const *h = r->headers; h && h[0]; h += 2) if (!strcasecmp(h[0], "Range")) range = h[1];
    if ((k->failing && fake_any(k, 100) < k->failing) || !range || !id) return SOTTO_NO_CONNECTION;
    if (k->spoils) { k->spoils--; return SOTTO_SERVER; }
    sscanf(range, "bytes=%lld-%lld", &from, &to);
    snprintf(title, sizeof title, "TITLE=Far %u", (u32)atoi(id + 5));
    flac_make(&music, (const char *[]){ title, NULL }, NULL, 0, 2);
    if (from < 0 || (u64)from >= music.size) return SOTTO_SERVER;
    size_t n = SO_MIN(size, music.size - (size_t)from);
    if (to >= from) n = SO_MIN(n, (size_t)(to - from) + 1);
    memcpy(buffer, music.at + from, n);
    return (i64)n;
}
// Sends the answers that are due. Returns the ms until the next one, -1: none.
static inline double fake_step(fake *k) {
    for (;;) {
        fake_ask a;
        double wait = -1;
        bool due = false;
        so_lock(&k->lock);
        double now = so_now();
        for (u32 i = 0; i < k->count && !due && k->s; i++) {
            if (k->asks[i].due <= now) { a = k->asks[i]; k->asks[i] = k->asks[--k->count]; due = true; }
            else if (wait < 0 || k->asks[i].due - now < wait) wait = k->asks[i].due - now;
        }
        so_unlock(&k->lock);
        if (!due) return wait;
        fake_answer(k, &a);
        free(a.with);
    }
}
static inline void fake_run(void *user) {
    fake *k = user;
    for (;;) {
        double wait = fake_step(k);
        so_lock(&k->lock);
        if (!k->quit) so_cond_wait(&k->more, &k->lock, k->count && k->s ? (i64)SO_MAX(wait, 0) + 1 : -1);
        bool quit = k->quit;
        so_unlock(&k->lock);
        if (quit) return;
    }
}
// ---- What the host calls ----
static inline void fake_http(void *user, const sotto_request *r) {
    fake *k = ((front *)user)->fake;
    fake_ask a = { .id = r->id, .to = -1 };
    for (const char *const *h = r->headers; h && h[0]; h += 2)
        if (!strcasecmp(h[0], "Range")) {
            long long from = 0, to = -1;
            sscanf(h[1], "bytes=%lld-%lld", &from, &to);
            a.from = from;
            a.to = to;
            a.ranged = true;
        }
    const char *call = strstr(r->url, "/rest/"), *query = strchr(r->url, '?');
    call = call ? call + 6 : "";
    snprintf(a.call, sizeof a.call, "%.*s", (int)strcspn(call, ".?"), call);
    size_t size = r->body_size ? r->body_size : query ? strlen(query + 1) : 0;
    a.with = malloc(size + 2);
    a.with[0] = '&';
    if (size) memcpy(a.with + 1, r->body_size ? r->body : query + 1, size);
    a.with[size + 1] = 0;
    so_lock(&k->lock);
    k->asked++;
    a.due = so_now() + (k->slow ? fake_any(k, k->slow) : 0);
    fake_room(k);
    k->asks[k->count++] = a;
    so_cond_signal(&k->more);
    so_unlock(&k->lock);
}
static inline void fake_cancel(void *user, u64 id) {
    fake *k = ((front *)user)->fake;
    so_lock(&k->lock);
    for (u32 i = 0; i < k->count; i++) if (k->asks[i].id == id) { free(k->asks[i].with); k->asks[i--] = k->asks[--k->count]; }
    so_unlock(&k->lock);
}
static inline i32 fake_secret(void *user, const char *key, char *value, size_t size) {
    fake *k = ((front *)user)->fake;
    so_lock(&k->lock);
    i32 n = !strcmp(key, "navidrome") && *k->secret ? snprintf(value, size, "%s", k->secret) : -1;
    so_unlock(&k->lock);
    return n;
}
static inline void fake_keep_secret(void *user, const char *key, const char *value) {
    fake *k = ((front *)user)->fake;
    EXPECT(!strcmp(key, "navidrome") && !(value && strstr(value, "password")), "the password is kept");
    so_lock(&k->lock); snprintf(k->secret, sizeof k->secret, "%s", value ? value : ""); so_unlock(&k->lock);
}
static inline void fake_start(fake *k, front *f, bool thread) {
    memset(k, 0, sizeof *k);
    so_mutex_init(&k->lock);
    so_cond_init(&k->more);
    k->chance = 7;
    f->fake = k;
    if (thread) CHECK(so_thread_start(&k->thread, fake_run, k, "far", SO_PRIORITY_NORMAL));
}
static inline void fake_opened(fake *k, sotto *s) { so_lock(&k->lock); k->s = s; so_cond_signal(&k->more); so_unlock(&k->lock); }
static inline void fake_stop(fake *k, bool thread) { // call before sotto_close; open requests stay unanswered
    so_lock(&k->lock); k->quit = true; so_cond_signal(&k->more); so_unlock(&k->lock);
    if (thread) so_thread_join(&k->thread);
}
static inline void fake_free(fake *k) { // call after sotto_close
    for (u32 i = 0; i < k->count; i++) free(k->asks[i].with);
    free(k->asks); free(k->out.at); free(k->picture.at);
    so_cond_free(&k->more); so_mutex_free(&k->lock);
}
#endif
