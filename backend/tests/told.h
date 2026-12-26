// An app whose requests go to the servers of server_sim.h, and the state of both sides as text. For test_told.c and
// test_both.c.
#include "server_sim.h"
#include "world.h"

// ---- The host: answers of the simulator, delivered after the call ----
static sim_reply queue[512];
static u32 queued;
static flac music;
static sotto *s;
static char base[300];
// The first playlist is empty on the server: what is on the disk at this moment is what a killed app would leave.
static bool kill_when_empty;
static u32 lose_at; // the answer to this request, counted from now, is lost; 0: none
static const char *gone_host; // nobody answers at this address
static void (*told_look)(const sotto_request *r, const char *path, sim_reply *out, so_line *l); // may change the answer; NULL: not used
static void app_http(void *user, const sotto_request *r) {
    (void)user;
    char host[200] = "";
    so_line l = { 0 };
    sim_reply out = { .id = r->id, .status = 200, .type = "application/json" };
    sscanf(r->url, "%*[a-z]://%199[^/?]", host);
    const char *path = strstr(r->url, "://") + 3 + strlen(host), *q = strchr(path, '?');
    q = q ? q + 1 : "";
    bool cut = lose_at && !--lose_at; // the server carries it out, but the answer and the connection are lost
    if (sim.away || (gone_host && !strcmp(host, gone_host))) out.problem = SOTTO_NO_CONNECTION;
    else if (sim.type == SOTTO_SOURCE_NAVIDROME) sub_answer(r, path, q, &out, &l);
    else if (sim.type == SOTTO_SOURCE_JELLYFIN) jf_answer(r, path, q, &out, &l);
    else px_answer(r, host, path, q, &out, &l);
    if (getenv("TRACE")) fprintf(stderr, "   %s %.150s %.100s: %d %d\n", r->method, r->url, r->body_size ? (const char *)r->body : "", out.problem, out.status);
    if (l.size > 4 && !memcmp(l.at, "fLaC", 4)) { l.size = 0; so_line_str(&l, (so_str){ (const char *)music.at, (u32)music.size }); }
    if (told_look && !out.problem) told_look(r, path, &out, &l);
    if (cut) { out.problem = SOTTO_NO_CONNECTION; sim.away = true; }
    out.size = l.size;
    out.body = so_line_take(&l);
    CHECK(queued < SO_LEN(queue));
    queue[queued++] = out;
    if (kill_when_empty && !sim.lists[0].count) {
        char command[800];
        snprintf(command, sizeof command, "cp -r '%s/app' '%s/killed'", base, base);
        CHECK(!system(command));
        kill_when_empty = false;
    }
}
static void app_cancel(void *user, uint64_t id) {
    (void)user;
    for (u32 i = 0; i < queued; i++)
        if (queue[i].id == id) {
            so_free(queue[i].body);
            memmove(queue + i, queue + i + 1, (--queued - i) * sizeof *queue);
            return;
        }
}
static void answer_all(void) {
    char date[40];
    snprintf(date, sizeof date, "Thu, 24 Dec 2026 08:%02u:%02u GMT", sim.library / 60, sim.library % 60);
    while (queued) {
        sim_reply r = queue[0];
        memmove(queue, queue + 1, --queued * sizeof *queue);
        if (r.problem) sotto_http_done(s, r.id, r.problem);
        else {
            sotto_http_head(s, r.id, r.status, (const char *const[]){ "Content-Type", r.type, "Date", date, NULL });
            sotto_http_body(s, r.id, r.body, r.size);
            sotto_http_done(s, r.id, SOTTO_OK);
        }
        so_free(r.body);
    }
}

// ---- The app ----
static front f;
static void start(const char *folder) {
    char path[400];
    snprintf(path, sizeof path, "%s/%s", base, folder);
    front_init(&f);
    sotto_host host = { .user = &f, .wake = front_wake, .http = app_http, .http_cancel = app_cancel };
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = path, .host = &host, .silent = 1, .manual = 1 };
    CHECK(!sotto_open(&c, &s));
    f.s = s;
}
static void stop(void) { sotto_close(s); s = NULL; while (queued) so_free(queue[--queued].body); }
static void settle(void) { // until nothing happens any more, including what is tried again later
    for (u32 still = 0, i = 0; still < 40 && i < 20000; i++) {
        bool busy = queued;
        answer_all();
        i32 wait = sotto_pump(s, 20);
        busy |= f.woken || queued;
        front_read(&f);
        sotto_scan_state t;
        sotto_get_scan(s, &t);
        still = busy || t.running || !wait ? 0 : still + 1;
        so_test_skip += still > 5 ? 20000 : 5;
    }
}
static sotto_id tracks[SIM_TRACKS];
static u32 number_in(sotto_id id) {
    sotto_track t;
    u32 n = 0;
    return sotto_get_tracks(s, &id, 1, &t) == 1 && sscanf(t.title, "Track \"%u\"", &n) == 1 ? n : 9999;
}
static void sign_in(void) {
    if (sim.type == SOTTO_SOURCE_PLEX) CHECK(!sotto_sign_in(s, sim.type, "", "", ""));
    else CHECK(!sotto_sign_in(s, sim.type, "http://sim.invalid", "admin", "secret-pw"));
    sotto_source o = { 0 };
    for (u32 i = 0; i < 50 && o.type != sim.type; i++) { settle(); sotto_get_source(s, &o); }
    CHECK(o.type == sim.type, "kind %u: not signed in", sim.type);
    settle();
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    CHECK(l && l->count == SIM_TRACKS, "%u tracks", l ? l->count : 0);
    for (u32 i = 0; l && i < l->count; i++) { u32 n = number_in(l->ids[i]); if (n < SIM_TRACKS) tracks[n] = l->ids[i]; }
    sotto_free_list(l);
}
static inline sim_list *there(const char *title) {
    for (u32 i = 0; i < SIM_LISTS; i++)
        if (sim.lists[i].id && !strcmp(sim.lists[i].title, title)) return &sim.lists[i];
    return NULL;
}
static sotto_id list(const char *title) {
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_id found = 0;
    for (u32 i = 0; l && i < l->count; i++) { sotto_playlist p; if (sotto_get_playlists(s, &l->ids[i], 1, &p) == 1 && !strcmp(p.title, title)) found = p.id; }
    sotto_free_list(l);
    return found;
}

// ---- The state as text: hearts, plays, playlists by name ----
typedef struct view { char text[8000], once[8000]; } view; // once: without what is there twice
static int by_text(const void *a_, const void *b_) { return strcmp(a_, b_); }
#define PUT(...) n += (size_t)snprintf(to + n, sizeof v->text - n, __VA_ARGS__)
static void view_with(view *v, const bool *liked, const i32 *plays, char (*lists)[1000], u32 count) {
    qsort(lists, count, sizeof *lists, by_text);
    for (u32 once = 0; once < 2; once++) {
        char *to = once ? v->once : v->text;
        size_t n = 0;
        PUT("liked");
        for (u32 i = 0; i < SIM_TRACKS; i++) if (liked[i]) PUT(" %u", i);
        PUT("; played");
        for (u32 i = 0; i < SIM_TRACKS; i++) if (plays[i]) PUT(" %u (%d)", i, once ? 1 : plays[i]);
        for (u32 i = 0; i < count; i++) if (!once || !i || strcmp(lists[i], lists[i - 1])) PUT("; %s", lists[i]);
    }
}
static view of_app(void) {
    static char lists[50][1000];
    static bool liked[SIM_TRACKS];
    static i32 plays[SIM_TRACKS];
    u32 count = 0;
    for (u32 i = 0; i < SIM_TRACKS; i++) { sotto_track t = { 0 }; sotto_get_tracks(s, &tracks[i], 1, &t); liked[i] = t.liked; plays[i] = (i32)t.plays; }
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count && count < 50; i++) {
        sotto_playlist p;
        if (!sotto_get_playlists(s, &l->ids[i], 1, &p) || !*p.title) continue; // "": the list of liked tracks
        size_t n = (size_t)snprintf(lists[count], sizeof *lists, "\"%s\"", p.title);
        sotto_list *in = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, p.id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
        for (u32 k = 0; in && k < in->count; k++) n += (size_t)snprintf(lists[count] + n, sizeof *lists - n, " %u", number_in(in->ids[k]));
        sotto_free_list(in);
        count++;
    }
    sotto_free_list(l);
    static view v;
    view_with(&v, liked, plays, lists, count);
    return v;
}
static view of_server(void) {
    static char lists[50][1000];
    u32 count = 0;
    for (u32 i = 0; i < SIM_LISTS && count < 50; i++) if (sim.lists[i].id) {
        size_t n = (size_t)snprintf(lists[count], sizeof *lists, "\"%s\"", sim.lists[i].title);
        for (u32 k = 0; k < sim.lists[i].count; k++) n += (size_t)snprintf(lists[count] + n, sizeof *lists - n, " %u", sim.lists[i].at[k].track);
        count++;
    }
    static view v;
    view_with(&v, sim.liked, sim.plays, lists, count);
    return v;
}
