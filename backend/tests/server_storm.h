// A user, their server and everything that can go wrong between them. The input bytes decide what happens; they come
// from the fuzzer, or are random in the tests. Answers arrive late, in any order, cut short, with other types, as a
// page of a proxy, or not at all. Memory runs out, the app is restarted, and tracks are deleted meanwhile.
// Checked: a sync that reports success has not lost a track; and when the storm is over, the library here equals the
// one on the server, and nothing is left to do.
#ifndef SERVER_STORM_H
#define SERVER_STORM_H
#include "server_sim.h"

extern u32 so_test_page;
static const u8 *storm_at; static size_t storm_left;
static u32 pick(u32 most) { // 0 to most
    u32 n = 0;
    if (!most) return 0;
    for (u32 i = most; i && storm_left; i >>= 8) { n = n << 8 | *storm_at++; storm_left--; }
    return n % (most + 1);
}
static client one, guest /* signs in */;
// An answer was changed in a way that nobody could notice, and not everything has been read again since.
static bool changed_text;
static bool changed_now, reads_all; // changed since this sync began; this sync reads everything
static u32 storm_ends;

// All texts with one chosen name become long.
static char long_name[64], names[200][64];
static u32 name_count, long_way;
static void make_long(sim_reply *r) {
    static const struct { const char *text; u32 count; } ways[] = { { "a", 5000 }, { "\\n", 3000 }, { "\xc3\xa4\\n", 40000 } };
    const char *p = r->body, *end = p + r->size, *from = p;
    if (r->problem || !p || (*p != '{' && *p != '[')) return;
    char name[64] = "";
    so_line out = { 0 };
    while (p < end) {
        if (*p++ != '"') continue;
        so_str t = { p, 0 };
        while (p < end && *p != '"') p += *p == '\\' ? 2 : 1;
        if (p >= end) break;
        t.size = (u32)(p - t.at);
        if (p[1] == ':') {
            snprintf(name, sizeof name, "%.*s", (int)t.size, t.at);
            u32 i = 0;
            while (i < name_count && strcmp(names[i], name)) i++;
            if (i == name_count && i < SO_LEN(names)) strcpy(names[name_count++], name);
        } else if (*long_name && !strcmp(name, long_name) && out.size < 500000) {
            so_line_str(&out, (so_str){ from, (u32)(p - from) });
            for (u32 i = 0; i < ways[long_way].count; i++) so_line_add(&out, ways[long_way].text);
            from = p;
        }
        p++;
    }
    so_line_str(&out, (so_str){ from, (u32)(end - from) });
    r->size = out.size;
    so_free(r->body);
    r->body = so_line_take(&out);
    CHECK(r->body);
}
static void twist(sim_reply *r) {
    static const char *const values[] = { "null", "7", "-1", "\"x\"", "[]", "{}", "true", "1e99", "99999999999999999999", "\"\"", "[[]]",
        ("\"\\" "ud800\"") /* half of a surrogate pair */ };
    u32 what = pick(40);
    if (r->problem || !r->body) return;
    if (what < 2) { r->problem = SOTTO_NO_CONNECTION; return; }
    if (what == 2) { static const i32 status[] = { 500, 503, 429, 404, 401, 403, 302, 204 }; r->status = status[pick(7)];
        if (r->status == 204) changed_text = changed_now = true; return; }
    if (what == 3 && r->size) { r->size = pick(r->size - 1); return; } // cut short, and nobody reports it
    if (what == 4) {
        static const char page[] = "<html><body>Sign in to the network</body></html>";
        r->size = SO_MIN(r->size, (u32)sizeof page - 1);
        memcpy(r->body, page, r->size);
        r->type = "text/html";
        return;
    }
    if (what == 5) { r->size = 0; return; }
    if (what == 6 && r->size) { r->body[pick(r->size - 1)] = (char)pick(255); changed_text = changed_now = true; return; }
    if (what == 8 && r->size) { // the texts with one name
        u32 at = pick(r->size - 1), from;
        while (at + 1 < r->size && (r->body[at] != '"' || r->body[at + 1] != ':')) at++;
        for (from = at; from && r->body[from - 1] != '"'; from--) {}
        snprintf(long_name, sizeof long_name, "%.*s", (int)(at - from), r->body + from);
        long_way = pick(2);
        make_long(r);
        *long_name = 0;
        changed_text = changed_now = true;
        return;
    }
    if (what != 7 || !r->size) return;
    // The value after some colon gets another type.
    u32 at = pick(r->size - 1);
    while (at < r->size && r->body[at] != ':') at++;
    if (at + 2 >= r->size) return;
    u32 end = ++at, depth = 0;
    bool text = false;
    for (; end < r->size; end++) {
        char c = r->body[end];
        if (c == '\\' && text) { end++; continue; }
        if (c == '"') text = !text;
        if (text) continue;
        if (c == '[' || c == '{') depth++;
        if ((c == ']' || c == '}') && !depth--) break;
        if (c == ',' && !depth) break;
    }
    end = SO_MIN(end, r->size);
    const char *v = values[pick(SO_LEN(values) - 1)];
    u32 n = (u32)strlen(v), size = r->size - (end - at) + n;
    char *t = so_alloc((size_t)size + 1, 1);
    CHECK(t);
    memcpy(t, r->body, at);
    memcpy(t + at, v, n);
    memcpy(t + at + n, r->body + end, r->size - end);
    so_free(r->body);
    r->body = t;
    r->size = size;
    changed_text = changed_now = true;
}

// The key that the library uses for a track. For Plex it includes the part (the file).
static const char *track_key(u32 t) {
    static char keys[4][32];
    static u32 next;
    char *k = keys[next++ % 4];
    snprintf(k, sizeof keys[0], sim.type == SOTTO_SOURCE_PLEX ? "%s/%u.%s" : "%s", key_of('t', t), 5000 + t, is_flac(t) ? "flac" : "mp3");
    return k;
}
static void storm_look(void) { // call after everything that may have called the client
    so_fail_alloc(0);
    if (one.ends != storm_ends && one.whole && !one.problem && !changed_text)
        for (u32 t = sim.first; t < SIM_TRACKS && !test_failures; t++) CHECK(find_track(&one, track_key(t)), "track %u was lost", t);
    if (one.ends != storm_ends && getenv("TRACE")) fprintf(stderr, "== end: problem %d, whole %d, %u tracks here, %u there\n", one.problem, one.whole,
        one.count, SIM_TRACKS - sim.first);
    // a short sync does not read again what arrived damaged
    if (one.ends != storm_ends && reads_all && !changed_now) changed_text = false;
    storm_ends = one.ends;
}
static void storm_sync(const char *mark, bool all) { reads_all = !*mark; if (reads_all) changed_now = false; so_server_sync(one.server, mark, all); }
static void storm_turn(void) { so_net_turn(one.net); storm_look(); }
static u32 some_track(void) { return SO_MIN(sim.first + pick(15), SIM_TRACKS - 1u); }
static void storm_login(const char *token) { // signs in without the dialogue
    char secret[80], hex[33], *text;
    snprintf(secret, sizeof secret, "%ssalt", token);
    so_md5(secret, strlen(secret), hex);
    snprintf(secret, sizeof secret, "t%s:salt", hex);
    so_login g = { .type = sim.type, .address = sim.type == SOTTO_SOURCE_PLEX ? "https://home.plex.direct:32400" :
        "http://sim", .user = "admin", .user_id = sim.type == SOTTO_SOURCE_NAVIDROME ? "" : "user-1", .name = "", .device_id = "id-s",
        .section = "", .server = "machine-1", .others = "", .device = "x", .token = sim.type == SOTTO_SOURCE_NAVIDROME ? secret : (char *)(uintptr_t)token };
    if (one.server) { i32 r = so_server_login(one.server, &g); if (!r) one.began = false; CHECK(r == SOTTO_OK || r == SOTTO_NO_MEMORY, "%d", r); return; }
    CHECK(!so_login_write(&g, &text) && !so_login_read(text, &one.login));
    so_free(text);
    client_serve(&one);
}
static void forget_track(void) { // the server deletes its first track
    for (u32 i = 0; i < SIM_LISTS; i++) for (u32 k = sim.lists[i].count; k--;) if (sim.lists[i].at[k].track == sim.first) {
        list_out(&sim.lists[i], k);
        list_changed(&sim.lists[i]);
    }
    sim.first++;
    sim.library++;
}

static void storm_playlist(u32 how) {
    char key[40] = "+1", keys[12][32];
    const char *tracks[12];
    u32 count = pick(11);
    for (u32 i = 0; i < count; i++) { snprintf(keys[i], sizeof keys[i], "%s", track_key(some_track())); tracks[i] = keys[i]; }
    if (how) { if (one.list_count) snprintf(key, sizeof key, "%.39s", one.lists[pick(one.list_count - 1)].key); }
    else snprintf(key, sizeof key, "+%u", pick(3));
    if (how == 2) so_server_playlist_gone(one.server, key);
    else so_server_playlist(one.server, key, pick(1) || !how ? "A \"name\"" : NULL, pick(3) ? tracks : NULL, count, NULL, NULL);
}
static void storm_restart(void) {
    u8 *text = NULL;
    size_t size = 0;
    char *mark = strdup(so_server_mark(one.server));
    i32 r = so_server_waiting(one.server, &text, &size);
    so_fail_alloc(0);
    so_server_free(one.server);
    one.server = NULL;
    one.began = false;
    client_serve(&one);
    if (!r && size && !pick(4)) text[pick((u32)size - 1)] = (u8)pick(255); // the disk damaged a byte
    if (!r) so_server_resume(one.server, text, size);
    if (*mark && !pick(4)) { mark[pick((u32)strlen(mark) - 1)] = '"'; changed_text = changed_now = true; }
    so_free(text);
    storm_sync(mark, false);
    free(mark);
}

// The library here must equal the one on the server. Only a sync of everything sees plays that were made elsewhere.
static void storm_same(bool plays) {
    CHECK(so_net_turn(one.net) == -1);
    CHECK(one.count == SIM_TRACKS - sim.first, "%u tracks of %u", one.count, SIM_TRACKS - sim.first);
    for (u32 t = sim.first; t < SIM_TRACKS && !test_failures; t++) {
        track *x = find_track(&one, track_key(t));
        CHECK(x && x->liked == sim.liked[t] && (x->plays == sim.plays[t] || !plays) && !strcmp(x->album_key, key_of('a', t / 10)),
            "track %u: liked %d of %d, %d plays of %d", t, x ? x->liked : -1, sim.liked[t], x ? x->plays : -1, sim.plays[t]);
    }
    u32 lists = 0;
    for (u32 i = 0; i < SIM_LISTS; i++) if (sim.lists[i].id) {
        const playlist *p = NULL;
        lists++;
        for (u32 k = 0; k < one.list_count; k++) if (!strcmp(one.lists[k].key, key_of('p', sim.lists[i].id))) p = &one.lists[k];
        CHECK(p && p->count == sim.lists[i].count && !strcmp(p->title, sim.lists[i].title), "playlist %u", sim.lists[i].id);
        for (u32 k = 0; p && !test_failures && k < p->count; k++) CHECK(!strcmp(p->tracks[k], track_key(sim.lists[i].at[k].track)));
    }
    CHECK(one.list_count == lists, "%u playlists of %u", one.list_count, lists);
}
// Both sides are equal at first. Then both change likes and playlists while an ordinary sync runs and nothing goes
// wrong. One more ordinary sync must be enough.
static void storm_calm(u32 luck) {
    for (u32 round = 0; round < 2; round++) {
        u32 ends = one.ends;
        char *mark = strdup(so_server_mark(one.server));
        one.began = false;
        sim.hold = !round;
        storm_sync(mark, false);
        free(mark);
        for (u32 i = 0; i < 40 && !round; i++) {
            luck = luck * 1103515245 + 12345;
            u32 t = sim.first + (luck >> 20) % SO_MIN(SIM_TRACKS - sim.first, 3), what = (luck >> 16) % 16, l = (luck >> 24) % 3;
            track *x = find_track(&one, track_key(t));
            const char *tracks[] = { track_key(SIM_TRACKS - 1), x->key };
            if (what < 3) { x->liked = (luck >> 28) & 1; so_server_like(one.server, SOTTO_TRACK, x->key, x->liked); }
            else if (what == 3) sim.liked[t] = !sim.liked[t];
            else if (what == 4 && one.list_count) so_server_playlist(one.server, one.lists[l % one.list_count].key, NULL, tracks + 1, 1, NULL, NULL);
            else if (what == 5) so_server_playlist(one.server, "+1", "Calm", tracks + 1, 1, NULL, NULL);
            else if (what == 6 && one.list_count) so_server_playlist_gone(one.server, one.lists[l % one.list_count].key);
            else if (what == 7 && sim.lists[l].id) { list_add(&sim.lists[l], t); list_changed(&sim.lists[l]); }
            else if (sim.held) sim_give(0);
            storm_turn();
        }
        while (sim.held) sim_give(0);
        sim.hold = false;
        for (u32 i = 0; i < 3000 && (one.ends == ends || so_net_turn(one.net) >= 0); i++) { so_net_turn(one.net); so_test_skip += 100; }
        CHECK(one.ends == ends + 1 && !one.problem, "%u ends, problem %d", one.ends - ends, one.problem);
    }
    storm_same(false);
}

static void storm_run(const u8 *bytes, size_t size) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    storm_at = bytes; storm_left = size;
    sim_begin(types[pick(2)]);
    sim.first = SIM_TRACKS - 1 - pick(15);
    sim.strict = size & 1;
    so_test_page = 2 + pick(9);
    so_test_skip = 1e6;
    so_test_still = true; // the same input must always do the same
    changed_text = changed_now = reads_all = false;
    storm_ends = 0;
    one = (client){ 0 };
    sotto_host h = sim_host(&one);
    client_open(&one, &h);
    so_sign_in *in = NULL;
    storm_login(sim.token);
    sim.hold = true;
    sim.twist = twist;
    while (storm_left && !test_failures) {
        u32 what = pick(47);
        if (!pick(30) && (what < 17 || what > 19)) so_fail_alloc(1 + pick(60));
        switch (what) {
        case 0: case 1: case 2: { char *mark = strdup(so_server_mark(one.server)); one.began = false;
            storm_sync(pick(3) ? mark : "", !pick(3)); free(mark); break; }
        case 3: case 4: so_server_like(one.server, SOTTO_TRACK, track_key(some_track()), pick(1)); break;
        case 5: so_server_like(one.server, SOTTO_ALBUM, key_of('a', SIM_ALBUMS - 1 - pick(3)), pick(1)); break;
        case 6: case 7:
            so_server_played(one.server, track_key(some_track()), so_date() - pick(5000));
            pick(3); // the kept inputs have a number here
            break;
        case 8: storm_playlist(0); break;
        case 9: case 10: storm_playlist(1); break;
        case 11: storm_playlist(2); break;
        case 12: so_server_lyrics(one.server, track_key(some_track()), on_lrc, &one); break;
        case 13: storm_restart(); break;
        case 14: so_server_cancel(one.server); one.began = false; break;
        case 15: if (pick(1)) snprintf(sim.token, sizeof sim.token, "token-%u", pick(9)); storm_login(sim.token); break;
        case 16: snprintf(sim.token, sizeof sim.token, "token-%u", pick(9)); break;
        case 17: if (sim.first < SIM_TRACKS - 2) forget_track(); break;
        case 18: { u32 t = some_track(); sim.liked[t] = !sim.liked[t]; break; }
        case 19: { sim_list *p = &sim.lists[pick(3)];
            if (p->id) { if (p->count && pick(1)) list_out(p, pick(p->count - 1)); else list_add(p, some_track()); list_changed(p); } else list_new("Theirs");
                break; }
        case 20: sim.away = pick(2) == 0; break;
        case 21: so_sign_in_free(in); guest.signed_in = false;
            in = so_sign_in_new(one.net, sim.type, "http://sim", sim.type == SOTTO_SOURCE_PLEX || !pick(2) ? "" : "admin", pick(3) ? "secret-pw" :
                "", "x", "id-s", on_code, on_signed_in, &guest); break;
        case 22: case 23: so_test_skip += pick(255) * 400; storm_turn(); break;
        default: if (sim.held) sim_give(pick(sim.held - 1)); storm_turn(); break;
        }
        storm_look();
    }
    // The storm is over.
    so_fail_alloc(0);
    so_sign_in_free(in);
    so_login_free(&guest.login);
    guest = (client){ 0 };
    sim.twist = NULL;
    sim.away = false;
    while (sim.held) sim_give(0);
    sim.hold = false;
    storm_turn();
    storm_login(sim.token);
    storm_look();
    for (u32 round = 0; round < 2 && !test_failures; round++) { // the first one may send waiting changes while it reads
        u32 ends = one.ends;
        one.began = false;
        storm_sync("", true);
        for (u32 i = 0; i < 3000 && (one.ends == ends || so_net_turn(one.net) >= 0); i++) { so_net_turn(one.net); so_test_skip += 100; }
        CHECK(one.ends == ends + 1 && !one.problem, "%u ends, problem %d", one.ends - ends, one.problem);
        storm_look();
    }
    storm_same(true);
    if (!test_failures) storm_calm((u32)so_hash(bytes, size, 1));
    client_close(&one);
    sim_end();
    so_test_page = 500;
    so_test_skip = 0;
    so_test_still = false;
}
#endif
