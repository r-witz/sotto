// One small library in memory and three kinds of servers that offer it, for the tests and the fuzzer. Subsonic and
// Jellyfin answer as the real servers did (Navidrome 0.66, Jellyfin 12.4), limited to what the library uses. Plex
// follows its documentation (developer.plex.tv) and was not compared with a real server.
// In the texts of the answers here, ' stands for ".
#ifndef SERVER_SIM_H
#define SERVER_SIM_H
#include "server_client.h"
#include <stdarg.h>

enum { SIM_TRACKS = 300, SIM_IN_ALBUM = 10, SIM_ALBUMS = SIM_TRACKS / SIM_IN_ALBUM, SIM_LISTS = 300, SIM_WAITING = 64 };
#define NONE UINT32_MAX
typedef struct sim_list { u32 id, count, room, changed; bool fresh; char title[200]; struct { u32 track, entry; } *at; } sim_list;
typedef struct sim_reply { so_net *net; u64 id; i32 status, problem; char *body; u32 size, total; const char *type; } sim_reply;
static struct sim {
    u32 type, first /* existing track; earlier ones were deleted */, last_id, library /* changes with the tracks */, clock, polls, answered;
    bool liked[SIM_TRACKS], album_liked[SIM_ALBUMS];
    i32 plays[SIM_TRACKS];
    sim_list lists[SIM_LISTS];
    char token[64];                    // the password for Subsonic
    bool away, hold;                   // hold: answers wait for sim_give
    // Subsonic: one unknown track makes the server refuse the whole request. Navidrome 0.66 accepts the others.
    bool strict;
    // Answers everything with this status and does nothing. Subsonic reports it in its own way.
    i32 refuse;
    const char *page;                  // not NULL: a proxy or a hotel network sends this page instead, with the status in refuse
    bool home_gone;                   // Plex: only the relay is left
    void (*twist)(sim_reply *r);       // lets the fuzzer change an answer
    sim_reply waiting[SIM_WAITING];
    u32 held;
} sim;

static void say(so_line *l, const char *form, ...) {
    char t[1200];
    va_list a;
    va_start(a, form);
    int n = vsnprintf(t, sizeof t, form, a);
    va_end(a);
    CHECK(n >= 0 && (size_t)n < sizeof t);
    for (char *c = t; *c; c++) if (*c == '\'') *c = '"';
    so_line_add(l, t);
}
static void comma(so_line *l) { if (l->size && l->at[l->size - 1] != '[') so_line_add(l, ","); }

// Finds the nth name=value and returns its value in out; false: there is none.
static bool param(const char *q, const char *name, u32 nth, char *out, size_t room) {
    while (*q) {
        char part[2][400] = { "", "" };
        u32 which = 0, n = 0;
        for (; *q && *q != '&'; q++) {
            char c = *q;
            if (c == '=' && !which) { part[0][n] = 0; which = 1; n = 0; continue; }
            if (c == '%') { c = (char)strtol((const char[]){ q[1], q[2], 0 }, NULL, 16); q += 2; }
            if (n < sizeof part[0] - 1) part[which][n++] = c;
        }
        part[which][n] = 0;
        if (*q) q++;
        if (!strcmp(part[0], name) && !nth--) { snprintf(out, room, "%s", part[1]); return true; }
    }
    if (room) *out = 0;
    return false;
}
static u32 number(const char *q, const char *name, u32 otherwise) { char t[40]; return param(q, name, 0, t, sizeof t) ? (u32)strtoul(t, NULL, 10) : otherwise; }

// Keys: Plex uses numbers, the others any text.
static const char *key_of(char kind, u32 n) {
    static char keys[8][16];
    static u32 next;
    char *k = keys[next++ % 8];
    if (sim.type == SOTTO_SOURCE_PLEX) snprintf(k, 16, "%u", n + (kind == 't' ? 1000 : kind == 'a' ? 500 : 9000)); else snprintf(k, 16, "%c%u", kind, n);
    return k;
}
static u32 index_of(char kind, const char *key) {
    u32 n;
    if (sim.type == SOTTO_SOURCE_PLEX) {
        n = (u32)strtoul(key, NULL, 10);
        u32 from = kind == 't' ? 1000 : kind == 'a' ? 500 : 9000;
        n = n >= from ? n - from : NONE;
    }
    else n = key[0] == kind && key[1] ? (u32)strtoul(key + 1, NULL, 10) : NONE;
    return (kind == 't' && (n < sim.first || n >= SIM_TRACKS)) || (kind == 'a' && n >= SIM_ALBUMS) ? NONE : n;
}

static sim_list *list_of(const char *key) {
    u32 id = index_of('p', key);
    for (u32 i = 0; i < SIM_LISTS; i++) if (id && sim.lists[i].id == id) return &sim.lists[i];
    return NULL;
}
static void list_changed(sim_list *p) { p->changed = ++sim.clock; }
static void list_add(sim_list *p, u32 track) {
    if (track == NONE) return;
    CHECK(so_reserve(&p->at, &p->room, (u64)p->count + 1));
    p->at[p->count].track = track;
    p->at[p->count++].entry = ++sim.last_id;
}
static void list_out(sim_list *p, u32 i) {
    if (i >= p->count) return;
    memmove(p->at + i, p->at + i + 1, (size_t)(p->count - i - 1) * sizeof *p->at);
    p->count--;
}
static void list_free(sim_list *p) { so_free(p->at); *p = (sim_list){ 0 }; }
static sim_list *list_new(const char *title) {
    for (u32 i = 0; i < SIM_LISTS; i++) if (!sim.lists[i].id) {
        sim_list *p = &sim.lists[i];
        p->id = ++sim.last_id;
        p->fresh = true;
        snprintf(p->title, sizeof p->title, "%s", title);
        list_changed(p);
        return p;
    }
    return NULL;
}

static void sim_end(void) {
    for (u32 i = 0; i < SIM_LISTS; i++) list_free(&sim.lists[i]);
    for (u32 i = 0; i < sim.held; i++) so_free(sim.waiting[i].body);
    sim = (struct sim){ 0 };
}
static void sim_begin(u32 type) {
    sim_end();
    sim = (struct sim){ .type = type, .last_id = 10, .library = 1, .clock = 100 };
    snprintf(sim.token, sizeof sim.token, "%s", type == SOTTO_SOURCE_NAVIDROME ? "secret-pw" : "good-token-1");
}

static const char *title_of(u32 t) { static char x[60]; snprintf(x, sizeof x, "Track \\\"%u\\\" \xc3\xa4", t); return x; }
static bool is_flac(u32 t) { return t % 3 == 0; }
#define LYRICS_OF(t) ((t) % 7 == 0 ? 1 : (t) % 7 == 1 ? 2 : 0) // 1: with times, 2: without

// ---- Subsonic ----
static void sub_song(so_line *l, u32 t) {
    comma(l);
    say(l, "{'id':'%s','isDir':false,'title':'%s','album':'Album %u','albumId':'%s','artist':'Artist %u','artistId':'x%u','track':%u,'discNumber':1,"
        "'year':1999,'duration':%u,", key_of('t', t), title_of(t), t / 10,
        key_of('a', t / 10), t / 30, t / 30, t % 10 + 1, 100 + t);
    say(l, "'suffix':'%s','contentType':'audio/x','bitRate':900,'samplingRate':44100,'bitDepth':16,'channelCount':2,'size':5000,"
        "'created':'2026-01-01T01:00:00.5+01:00','musicBrainzId':'mb','artists':[{'id':'x','name':'One'},{'id':'y','name':'Two'}],"
        "'replayGain':{'trackGain':-6.5,'trackPeak':0.5,'albumGain':-7.25,'albumPeak':1.0},'coverArt':'mf-%u'", is_flac(t) ? "flac" : "mp3", t);
    if (sim.liked[t]) say(l, ",'starred':'2026-01-02T00:00:00Z'");
    if (sim.plays[t]) say(l, ",'playCount':%d", sim.plays[t]);
    say(l, ",'genres':[{'name':'Rock'},{'name':'Pop'}]}");
}
static void sub_album(so_line *l, u32 a) {
    comma(l);
    say(l, "{'id':'%s','name':'Album %u','coverArt':'al-%u','songCount':10,'created':'2026-01-01T00:00:00Z'%s,'recordLabels':[{'name':'Label'}]}",
        key_of('a', a), a, a, sim.album_liked[a] ? ",'starred':'2026-01-02T00:00:00Z'" : "");
}
static bool sub_unknown(const char *q) {
    char v[200];
    for (u32 i = 0; param(q, "id", i, v, sizeof v); i++) if (index_of('t', v) == NONE) return true;
    return false;
}
static void sub_answer(const sotto_request *r, const char *path, const char *query, sim_reply *out, so_line *l) {
    const char *q = r->body_size ? r->body : query;
    char v[400], salt[100], text[200], hex[33];
    #define CALL(name) (!strncmp(path, "/rest/" name ".view", sizeof("/rest/" name ".view") - 1))
    param(q, "v", 0, v, sizeof v);
    param(q, "c", 0, salt, sizeof salt);
    CHECK(!strcmp(v, "1.16.1") && !strcmp(salt, "Sotto") && param(q, "f", 0, v, sizeof v) && !strcmp(v, "json"));
    say(l, "{'subsonic-response':{'version':'1.16.1','type':'navidrome','serverVersion':'1','openSubsonic':true,");
    if (CALL("getOpenSubsonicExtensions")) {
        CHECK(!param(q, "t", 0, v, sizeof v));
        say(l, "'status':'ok','openSubsonicExtensions':[{'name':'formPost','versions':[1]}]}}");
        return;
    }
    if (param(q, "apiKey", 0, v, sizeof v)) {
        CHECK(!param(q, "u", 0, salt, sizeof salt));
        if (strcmp(v, "key-1")) say(l, "'status':'failed','error':{'code':44,'message':'Invalid API key'}}}");
        else say(l, "'status':'ok','tokenInfo':{'username':'admin'}}}");
        return;
    }
    param(q, "s", 0, salt, sizeof salt);
    snprintf(text, sizeof text, "%s%s", sim.token, salt);
    so_md5(text, strlen(text), hex);
    if (!param(q, "t", 0, v, sizeof v) || strcmp(v, hex) || !param(q, "u", 0, v, sizeof v) || strcmp(v, "admin")) {
        say(l, "'status':'failed','error':{'code':40,'message':'Wrong username or password'}}}");
        return;
    }
    char id[100];
    param(q, "id", 0, id, sizeof id);
    const char *failed = NULL;
    say(l, "'status':'ok'");
    if (CALL("ping")) {}
    else if (CALL("getScanStatus")) say(l, ",'scanStatus':{'scanning':false,'count':%u,'folderCount':30,'lastScan':'2026-01-01T00:00:%02u.%uZ'}",
        SIM_TRACKS - sim.first, sim.library % 60, sim.library);
    else if (CALL("getPlaylists")) {
        say(l, ",'playlists':{'playlist':[");
        for (u32 i = 0; i < SIM_LISTS; i++) if (sim.lists[i].id) {
            comma(l);
            say(l, "{'id':'%s','name':", key_of('p', sim.lists[i].id));
            so_line_json(l, so_str_of(sim.lists[i].title));
            say(l, ",'songCount':%u,'readonly':false,'changed':'%u'}", sim.lists[i].count, sim.lists[i].changed);
        }
        say(l, "]}");
    } else if (CALL("getStarred2")) {
        say(l, ",'starred2':{'album':[");
        for (u32 a = 0; a < SIM_ALBUMS; a++) if (sim.album_liked[a]) sub_album(l, a);
        say(l, "],'song':[");
        for (u32 t = sim.first; t < SIM_TRACKS; t++) if (sim.liked[t]) sub_song(l, t);
        say(l, "]}");
    } else if (CALL("getAlbumList2")) {
        u32 from = number(q, "offset", 0), n = number(q, "size", 10);
        say(l, ",'albumList2':{'album':[");
        from += sim.first / SIM_IN_ALBUM;
        for (u32 a = from; a < SIM_ALBUMS && a - from < n; a++) sub_album(l, a);
        say(l, "]}");
    } else if (CALL("search3")) {
        u32 from = number(q, "songOffset", 0), n = number(q, "songCount", 20);
        say(l, ",'searchResult3':{'song':[");
        for (u32 t = sim.first + from; t < SIM_TRACKS && t - sim.first - from < n; t++) sub_song(l, t);
        say(l, "]}");
    } else if (CALL("getPlaylist") && list_of(id)) {
        sim_list *p = list_of(id);
        say(l, ",'playlist':{'id':'%s','entry':[", id);
        for (u32 i = 0; i < p->count; i++) sub_song(l, p->at[i].track);
        say(l, "]}");
    } else if (CALL("createPlaylist")) {
        char key[40];
        bool old = param(q, "playlistId", 0, key, sizeof key);
        param(q, "name", 0, v, sizeof v);
        sim_list *p = old ? list_of(key) : list_new(v);
        if (p) {
            if (param(q, "songId", 0, v, sizeof v)) p->count = 0;
            for (u32 i = 0; param(q, "songId", i, v, sizeof v); i++) list_add(p, index_of('t', v));
            if (old) list_changed(p);
            say(l, ",'playlist':{'id':'%s','songCount':%u}", key_of('p', p->id), p->count);
        } else failed = "70";
    } else if (CALL("updatePlaylist") && param(q, "playlistId", 0, v, sizeof v) && list_of(v)) {
        sim_list *p = list_of(v);
        if (param(q, "name", 0, v, sizeof v)) snprintf(p->title, sizeof p->title, "%.190s", v);
        for (u32 i = p->count; i--;) for (u32 k = 0; param(q, "songIndexToRemove", k, v, sizeof v); k++) if (strtoul(v, NULL, 10) == i) {
            list_out(p, i);
            break;
        }
        for (u32 k = 0; param(q, "songIdToAdd", k, v, sizeof v); k++) list_add(p, index_of('t', v));
        list_changed(p);
    } else if (CALL("deletePlaylist") && list_of(id)) list_free(list_of(id));
    else if ((CALL("star") || CALL("scrobble")) && sim.strict && sub_unknown(q)) failed = "70"; // and nothing is done
    else if (CALL("star") || CALL("unstar")) for (u32 of_album = 0, i = 0; of_album < 2;) {
        if (!param(q, of_album ? "albumId" : "id", i++, v, sizeof v)) { of_album++; i = 0; continue; }
        u32 t = index_of('t', v), a = index_of('a', v);
        if (t != NONE) sim.liked[t] = CALL("star"); else if (a != NONE) sim.album_liked[a] = CALL("star"); else failed = "70";
    } else if (CALL("scrobble")) for (u32 i = 0; param(q, "id", i, v, sizeof v); i++) {
        u32 t = index_of('t', v);
        if (t != NONE) sim.plays[t]++; else failed = "70";
    }
    else if (CALL("getLyricsBySongId") && index_of('t', id) != NONE) {
        u32 has = LYRICS_OF(index_of('t', id));
        say(l, ",'lyricsList':{%s}", has == 1 ? "'structuredLyrics':[{'lang':'xxx','synced':true,'line':[{'start':500,'value':'First line \xc3\xa4'},"
            "{'start':1250,'value':'Second \\\"line\\\"'}]}]" :
            has ? "'structuredLyrics':[{'lang':'xxx','synced':false,'line':[{'value':'Only text'},{'value':'no times'}]}]" : "");
    } else if (CALL("getCoverArt") || (CALL("stream") && index_of('t', id) != NONE)) {
        bool small = param(q, "size", 0, v, sizeof v) || param(q, "maxBitRate", 0, v, sizeof v);
        l->size = 0;
        say(l, "%s", CALL("stream") ? small ? "OggS" : "fLaC" : "JPEG");
        while (l->size < (small ? 2000u : 5000u)) so_line_add(l, "0123456789abcdef");
        out->type = CALL("stream") ? "audio/flac" : "image/jpeg";
        return;
    } else failed = "70";
    if (failed) { l->size = 0; say(l, "{'subsonic-response':{'status':'failed','error':{'code':%s,'message':'not found'}}}", failed); return; }
    say(l, "}}");
}

// ---- Jellyfin ----
static void jf_item(so_line *l, char kind, u32 n) {
    comma(l);
    if (kind == 'p') {
        say(l, "{'Id':'%s','Type':'Playlist','CanDelete':true,'ChildCount':%u,'Etag':'%u','Name':", key_of('p', sim.lists[n].id), sim.lists[n].count,
            sim.lists[n].changed);
        so_line_json(l, so_str_of(sim.lists[n].title));
        say(l, "}");
        return;
    }
    if (kind == 'a') { say(l, "{'Id':'%s','Type':'MusicAlbum','Name':'Album %u','SortName':'album %u','DateCreated':'2026-01-01T00:00:00.0000000Z',"
        "'Studios':[{'Name':'Label','Id':'l'}],'ImageTags':{'Primary':'ff'},'UserData':{'IsFavorite':%s}}",
        key_of('a', n), n, n, sim.album_liked[n] ? "true" : "false"); return; }
    say(l, "{'Id':'%s','Type':'Audio','Name':'%s','Album':'Album %u','AlbumId':'%s','AlbumPrimaryImageTag':'ff','AlbumArtist':'Artist %u',"
        "'Artists':['Artist %u','Two'],'ArtistItems':[{'Name':'One','Id':'x'},{'Name':'Two','Id':'y'}],'NormalizationGain':-6.5,"
        "'DateCreated':'2025-12-31T19:30:00.0000000-04:30','ProviderIds':{'MusicBrainzRecording':'mb','MusicBrainzAlbum':'mb-a'},"
        "'IndexNumber':%u,'ParentIndexNumber':1,", key_of('t', n), title_of(n), n / 10,
        key_of('a', n / 10), n / 30, n / 30, n % 10 + 1);
    say(l, "'RunTimeTicks':%u0000000,'ProductionYear':1999,'HasLyrics':%s,'Genres':['Rock','Pop'],'UserData':{'PlayCount':%d,'IsFavorite':%s},", 100 + n,
        LYRICS_OF(n) ? "true" : "false", sim.plays[n], sim.liked[n] ? "true" : "false");
    say(l, "'MediaStreams':[{'Type':'EmbeddedImage','Codec':'mjpeg'},{'Type':'Audio','Codec':'%s','SampleRate':%d,'BitDepth':%d,'Channels':2,"
        // DSD64, in the numbers of Jellyfin
        "'BitRate':900000}]}", n == 7 ? "dsd_lsbf_planar" : is_flac(n) ? "flac" : "mp3", n == 7 ? 352800 : 44100, n == 7 ? 8 : 16);
}
static void jf_ids(sim_list *p, const char *body) { // "Ids": a track that is named twice in one change is kept once
    so_json j = so_json_open(body, strlen(body));
    so_str key;
    char t[400];
    if (so_json_object(&j)) while (so_json_key(&j, &key)) {
        if (so_str_same(key, SO_STR("Name"))) {
            so_str s = so_json_string(&j, t, sizeof t);
            snprintf(p->title, sizeof p->title, "%.*s", (int)SO_MIN(s.size, 190u), s.at);
        }
        else if (so_str_same(key, SO_STR("Ids")) && so_json_array(&j)) {
            p->count = 0;
            while (so_json_item(&j)) {
                so_str s = so_json_string(&j, t, sizeof t - 1);
                char k[40];
                snprintf(k, sizeof k, "%.*s", (int)SO_MIN(s.size, 30u), s.at);
                u32 track = index_of('t', k);
                bool there = false;
                for (u32 i = 0; i < p->count; i++) there |= p->at[i].track == track;
                if (!there) list_add(p, track);
            }
        } else so_json_skip(&j);
    }
}
static void jf_answer(const sotto_request *r, const char *path, const char *q, sim_reply *out, so_line *l) {
    const char *who = so_header(r->headers, "Authorization"), *body = r->body_size ? r->body : "";
    char v[400], id[40] = "", want[100];
    bool post = !strcmp(r->method, "POST"), gone = !strcmp(r->method, "DELETE");
    CHECK(!strncmp(who, "MediaBrowser ", 13) && strstr(who, "Client=\"Sotto\"") && strstr(who, "DeviceId=\"") && strstr(who, "Version=\""));
    snprintf(want, sizeof want, "Token=\"%s\"", sim.token);
    if (!strncmp(path, "/System/Info/Public", 19)) {
        CHECK(!strstr(who, "Token"));
        say(l, "{'LocalAddress':'http://x','ServerName':'Sim','Version':'12.4.0','ProductName':'Jellyfin Server','Id':'server-1',"
            "'StartupWizardCompleted':true}");
        return;
    }
    if (!strncmp(path, "/Users/AuthenticateByName", 25)) {
        if (strcmp(body, "{\"Username\":\"admin\",\"Pw\":\"secret-pw\"}")) { out->status = 401; return; }
        say(l, "{'User':{'Name':'admin','ServerId':'server-1','Id':'user-1'},'SessionInfo':{'Id':'no'},'AccessToken':'%s','ServerId':'server-1'}", sim.token);
        return;
    }
    if (!strncmp(path, "/QuickConnect/Initiate", 22) && post) { sim.polls = 0; say(l, "{'Authenticated':false,'Secret':'hush','Code':'123456'}"); return; }
    if (!strncmp(path, "/QuickConnect/Connect", 21)) {
        if (!param(q, "secret", 0, v, sizeof v) || strcmp(v, "hush")) { out->status = 404; return;
            } say(l, "{'Authenticated':%s,'Secret':'hush','Code':'123456'}", ++sim.polls > 3 ? "true" : "false");
        return;
    }
    if (!strncmp(path, "/Users/AuthenticateWithQuickConnect", 35)) {
        if (sim.polls < 4 || !strstr(body, "\"hush\"")) { out->status = 401; return;
            } say(l, "{'User':{'Name':'admin','Id':'user-1'},'AccessToken':'%s','ServerId':'server-1'}", sim.token);
        return;
    }
    if (!strstr(who, want)) { out->status = 401; return; }
    if (!strncmp(path, "/Items?", 7)) {
        bool known = param(q, "userId", 0, v, sizeof v) && !strcmp(v, "user-1");
        if (!known && sim.twist) { out->status = 400; return; } // the twisted answer gave the library another id
        CHECK(known && param(q, "Recursive", 0, v, sizeof v));
        param(q, "IncludeItemTypes", 0, want, sizeof want);
        u32 from = number(q, "StartIndex", 0), most = number(q, "Limit", NONE), count = 0, skip = from, all = SIM_TRACKS - sim.first;
        bool liked = param(q, "isFavorite", 0, v, sizeof v);
        // The time stands for the last change.
        if (param(q, "minDateLastSaved", 0, v, sizeof v)) all = strtoul(v + 17, NULL, 10) + 60 * strtoul(v + 14, NULL, 10) < sim.library ? 1 : 0;
        say(l, "{'Items':[");
        if (strstr(want, "Playlist")) { for (u32 i = all = 0; i < SIM_LISTS; i++) if (sim.lists[i].id) { jf_item(l, 'p', i); all++; } }
        else {
            for (u32 t = sim.first; strstr(want, "Audio") && t < SIM_TRACKS; t++) if (!liked || sim.liked[t]) {
                if (skip) skip--;
                else if (count < most) { jf_item(l, 't', t); count++; }
            }
            if (strstr(want, "MusicAlbum")) {
                if (!liked) all = SIM_ALBUMS - sim.first / SIM_IN_ALBUM;
                for (u32 a = sim.first / SIM_IN_ALBUM; a < SIM_ALBUMS; a++) if (!liked || sim.album_liked[a]) {
                    if (skip) skip--;
                    else if (count < most) { jf_item(l, 'a', a); count++; }
                }
            }
        }
        say(l, "],'TotalRecordCount':%u,'StartIndex':%u}", liked ? 0 : all, from);
        return;
    }
    sscanf(path, "/%*[A-Za-z]/%39[^/?]", id);
    sim_list *p = list_of(id);
    u32 t = index_of('t', id), a = index_of('a', id);
    if (!strncmp(path, "/UserFavoriteItems/", 19)) {
        if (t != NONE) sim.liked[t] = post;
        else if (a != NONE) sim.album_liked[a] = post;
        else out->status = 404;
        say(l, "{}");
    }
    else if (!strncmp(path, "/UserPlayedItems/", 17) && t != NONE && post) { sim.plays[t]++; say(l, "{}"); }
    else if (!strncmp(path, "/Sessions/Playing", 17) && post) { // a play counts when it begins
        CHECK(sscanf(body, "{\"ItemId\":\"%39[^\"]", id) == 1);
        t = index_of('t', id);
        if (t == NONE) out->status = 404; else { if (!strstr(path, "Stopped")) sim.plays[t]++; out->status = 204; }
    } else if (!strncmp(path, "/Playlists", 10) && !path[10] && post) {
        p = list_new("");
        if (!p) { out->status = 500; return; }
        jf_ids(p, body);
        say(l, "{'Id':'%s'}", key_of('p', p->id));
    } else if (p && !strncmp(path, "/Playlists/", 11) && post) {
        // The first change after the creation is lost, as with Jellyfin 12.4 when it follows quickly.
        if (p->fresh) p->fresh = false; else { jf_ids(p, body); list_changed(p); }
        out->status = 204;
    } else if (p && !strncmp(path, "/Playlists/", 11)) {
        say(l, "{'Items':[");
        for (u32 i = 0; i < p->count; i++) jf_item(l, 't', p->at[i].track);
        say(l, "],'TotalRecordCount':%u,'StartIndex':0}", p->count);
    } else if (p && gone && !strncmp(path, "/Items/", 7)) { list_free(p); out->status = 204; }
    else if (t != NONE && strstr(path, "/Lyrics")) {
        if (!LYRICS_OF(t)) { out->status = 404; return; }
        say(l, "{'Metadata':{},'Lyrics':[%s]}", LYRICS_OF(t) == 1 ?
            "{'Text':'First line \xc3\xa4','Start':5000000},{'Text':'Second \\\"line\\\"','Start':12500000}" : "{'Text':'Only text'},{'Text':'no times'}");
    } else if (strstr(path, "/Images/Primary") || (t != NONE && !strncmp(path, "/Audio/", 7))) {
        bool sound = !strncmp(path, "/Audio/", 7), small = strstr(path, "/universal") || param(q, "fillWidth", 0, v, sizeof v);
        say(l, "%s", sound ? small ? "OggS" : "fLaC" : "JPEG");
        while (l->size < (small ? 2000u : 5000u)) so_line_add(l, "0123456789abcdef");
        out->type = sound ? "audio/flac" : "image/jpeg";
    } else out->status = 404;
}

// ---- Plex ----
static void px_item(so_line *l, char kind, u32 n, u32 entry) {
    comma(l);
    if (kind == 'p') {
        const sim_list *p = &sim.lists[n];
        say(l, "{'ratingKey':'%s','type':'playlist','playlistType':'audio','smart':false,'leafCount':%u,'updatedAt':%u,'title':", key_of('p', p->id), p->count,
            p->changed);
        so_line_json(l, so_str_of(p->title));
        say(l, "}");
        return;
    }
    if (kind == 'a') {
        say(l, "{'ratingKey':'%s','type':'album','title':'Album %u','parentTitle':'Artist %u','thumb':'/library/metadata/%s/thumb/1','addedAt':1760000000,"
            "'studio':'Label'%s}", key_of('a', n), n, n / 3, key_of('a', n), sim.album_liked[n] ? ",'userRating':10.0" : "");
        return;
    }
    say(l, "{'ratingKey':'%s','key':'/library/metadata/%s','type':'track','title':'%s','parentTitle':'Album %u','parentRatingKey':'%s',"
        "'grandparentTitle':'Artist %u','grandparentRatingKey':'%u','index':%u,'parentIndex':1,", key_of('t', n), key_of('t', n), title_of(n),
        n / 10, key_of('a', n / 10), n / 30, 100 + n / 30, n % 10 + 1);
    if (sim.liked[n]) say(l, "'userRating':10.0,");
    if (sim.plays[n]) say(l, "'viewCount':%d,'lastViewedAt':1760000000,", sim.plays[n]);
    if (entry) say(l, "'playlistItemID':%u,", entry);
    say(l, "'Genre':[{'tag':'Rock'},{'tag':'Pop'}],");
    say(l, "'duration':%u000,'addedAt':1760000000,'thumb':'/library/metadata/%s/thumb/1','Media':[{'id':1,'bitrate':900,'audioChannels':2,'audioCodec':'%s',"
        "'container':'x','Part':[{'id':%u,'key':'/library/parts/%u/1/file.%s','size':5000,'file':'/m/x'", 100 + n,
        key_of('a', n / 10), is_flac(n) ? "flac" : "mp3", 5000 + n, 5000 + n, is_flac(n) ? "flac" : "mp3");
    if (LYRICS_OF(n)) say(l, ",'Stream':[{'id':1,'streamType':2,'codec':'flac'},{'id':2,'streamType':4,'key':'/library/streams/%u'}]", n);
    say(l, "}]}]}");
}
static void px_uri(sim_list *p, const char *q) { // reads server://ID/com.plexapp.plugins.library/library/metadata/1,2,3
    char u[4000];
    static const char start[] = "server://machine-1/com.plexapp.plugins.library/library/metadata/";
    const char *from = strstr(q, "uri=");
    if (!from) return;
    u32 n = 0;
    for (from += 4; *from && *from != '&' && n < sizeof u - 1; from++) {
        char c = *from;
        if (c == '%') { c = (char)strtol((const char[]){ from[1], from[2], 0 }, NULL, 16); from += 2; } u[n++] = c;
    }
    u[n] = 0;
    CHECK(!strncmp(u, start, sizeof start - 1), "%s", u);
    for (char *k = u + sizeof start - 1, *end; *k; k = end) { end = k + strcspn(k, ","); if (*end) *end++ = 0; list_add(p, index_of('t', k)); }
}
static void px_answer(const sotto_request *r, const char *host, const char *path, const char *q, sim_reply *out, so_line *l) {
    const char *token = so_header(r->headers, "X-Plex-Token");
    bool tv = !strcmp(host, "clients.plex.tv"), get = !strcmp(r->method, "GET"), put = !strcmp(r->method, "PUT"), gone = !strcmp(r->method, "DELETE");
    char v[400], id[40] = "", entry[40] = "";
    CHECK(*so_header(r->headers, "X-Plex-Client-Identifier") && !strcmp(so_header(r->headers, "X-Plex-Product"), "Sotto") &&
        !strcmp(so_header(r->headers, "Accept"), "application/json"));
    CHECK(!strstr(r->url, "token") && !strstr(r->url, "Token"), "%s", r->url);
    if (tv) { // the token of the account is sent here, and nowhere else
        CHECK(!strncmp(r->url, "https://", 8) && strcmp(token, sim.token) && strcmp(token, "friend-token"), "%s", token);
        if (!strcmp(path, "/api/v2/pins") && !strcmp(r->method, "POST")) {
            sim.polls = 0;
            out->status = 201;
            say(l, "{'id':77,'code':'ABCD','authToken':null,'expiresIn':900}");
            return;
        }
        if (!strcmp(path, "/api/v2/pins/77")) {
            if (++sim.polls > 3) say(l, "{'id':77,'code':'ABCD','authToken':'account-token'}");
            else say(l, "{'id':77,'code':'ABCD','authToken':null}");
            return;
        }
        if (strcmp(token, "account-token")) { out->status = 401; say(l, "{'errors':[{'code':1001}]}"); return; }
        if (!strcmp(path, "/api/v2/user")) { say(l, "{'id':5,'uuid':'account-1','username':'admin','title':'Admin','email':'secret'}"); return; }
        CHECK(!strncmp(path, "/api/v2/resources?", 18));
        say(l, "[{'name':'TV','provides':'client,player','clientIdentifier':'c','owned':true,'accessToken':'no','connections':[]},");
        say(l, "{'name':'Of a friend','provides':'server','clientIdentifier':'machine-2','owned':false,'accessToken':'friend-token',"
            "'connections':[{'uri':'https://friend.plex.direct:32400','local':false,'relay':false}]},");
        say(l, "{'name':'Home','provides':'client,server','clientIdentifier':'machine-1','owned':true,'accessToken':'%s',"
            "'connections':[{'uri':'https://relay.plex.direct:443','local':false,'relay':true},"
            "{'uri':'https://foreign.plex.direct:32400','local':true,'relay':false},", sim.token);
        say(l, "{'uri':'https://away.plex.direct:32400','local':true,'relay':false},{'uri':'https://other.plex.direct:32400','local':true,'relay':false},"
            "{'uri':'https://home.plex.direct:32400','local':false,'relay':false}]}]");
        return;
    }
    if (!strcmp(host, "away.plex.direct:32400")) { out->problem = SOTTO_NO_CONNECTION; return; }
    if (!strcmp(host, "foreign.plex.direct:32400")) { out->problem = SOTTO_NOT_TRUSTED; return; } // before anything was sent
    if (sim.home_gone && !strcmp(host, "home.plex.direct:32400")) { out->problem = SOTTO_NO_CONNECTION; return; }
    if (!strcmp(path, "/identity")) {
        CHECK(!*token, "a token for a server that is not known yet");
        say(l, "{'MediaContainer':{'size':0,'claimed':true,'machineIdentifier':'%s','version':'1.43'}}", !strcmp(host, "other.plex.direct:32400") ?
            "machine-9" : "machine-1");
        return;
    }
    CHECK(strcmp(host, "other.plex.direct:32400") && strcmp(token, "account-token"), "%s to %s", token, host);
    if (strcmp(token, sim.token)) { out->status = 401; out->type = "text/html"; say(l, "<html><head><title>Unauthorized</title></head></html>"); return; }
    if (!strcmp(path, "/library/sections/all")) {
        say(l, "{'MediaContainer':{'size':2,'Directory':[{'key':'1','type':'movie','contentChangedAt':5},{'key':'3','type':'artist','title':'Music',"
            "'contentChangedAt':%u}]}}", sim.library);
        return;
    }
    if (!strncmp(path, "/library/all?", 13) && get) {
        u32 type = number(q, "type", 0), from = number(q, "X-Plex-Container-Start", 0), most = number(q, "X-Plex-Container-Size", NONE), all = 0, size = 0;
        bool liked = param(q, "userRating>>", 0, v, sizeof v);
        CHECK((type == 9 || type == 10) && (!liked || !strcmp(v, "9")));
        so_line items = { 0 };
        u32 end = type == 10 ? SIM_TRACKS : SIM_ALBUMS;
        so_line_add(&items, "[");
        for (u32 i = type == 10 ? sim.first : sim.first / SIM_IN_ALBUM; i < end; i++) if (!liked || (type == 10 ? sim.liked[i] : sim.album_liked[i])) {
            if (all >= from && size < most) { px_item(&items, type == 10 ? 't' : 'a', i, 0); size++; } all++;
        }
        say(l, "{'MediaContainer':{'size':%u,'totalSize':%u,'offset':%u,'Metadata':", size, all, from);
        so_line_str(l, (so_str){ items.at, items.size });
        so_line_add(l, "]}}");
        so_free(so_line_take(&items));
        return;
    }
    if (!strncmp(path, "/playlists?", 11)) {
        sim_list *p = NULL;
        if (!get) {
            CHECK(param(q, "type", 0, v, sizeof v) && !strcmp(v, "audio") && param(q, "smart", 0, v, sizeof v) && !strcmp(v, "0"));
            param(q, "title", 0, v, sizeof v);
            if (!(p = list_new(v))) { out->status = 500; return; } px_uri(p, q);
        }
        say(l, "{'MediaContainer':{'size':1,'Metadata':[");
        for (u32 i = 0; i < SIM_LISTS; i++) if (sim.lists[i].id && (!p || p == &sim.lists[i])) px_item(l, 'p', i, 0);
        say(l, "]}}");
        return;
    }
    if (!strncmp(path, "/:/rate?", 8) && put) {
        CHECK(param(q, "identifier", 0, v, sizeof v) && !strcmp(v, "com.plexapp.plugins.library") && param(q, "key", 0, id, sizeof id) &&
            param(q, "rating", 0, v, sizeof v));
        u32 t = index_of('t', id), a = index_of('a', id);
        if (t != NONE) sim.liked[t] = atoi(v) >= 10; else if (a != NONE) sim.album_liked[a] = atoi(v) >= 10; else out->status = 404;
        return;
    }
    if (!strncmp(path, "/:/scrobble?", 12) && put) {
        param(q, "key", 0, id, sizeof id);
        u32 t = index_of('t', id);
        if (t != NONE) sim.plays[t]++;
        else out->status = 404;
        return;
    }
    if (sscanf(path, "/playlists/%39[^/?]/items/%39[^/?]", id, entry) >= 1 && !strncmp(path, "/playlists/", 11)) {
        sim_list *p = list_of(id);
        u32 at = 0;
        if (!p) { out->status = 404; return; }
        if (*entry) while (at < p->count && p->at[at].entry != strtoul(entry, NULL, 10)) at++;
        if (*entry && at == p->count) { out->status = 404; return; }
        if (get) {
            CHECK(sim.twist || strstr(path, "/items"), "%s", path);
            say(l, "{'MediaContainer':{'size':%u,'leafCount':%u,'Metadata':[", p->count, p->count);
            for (u32 i = 0; i < p->count; i++) px_item(l, 't', p->at[i].track, p->at[i].entry);
            say(l, "]}}");
            return;
        }
        if (*entry && strstr(path, "/move")) {
            __typeof__(*p->at) e = p->at[at];
            u32 after = number(q, "after", 0), to = 0;
            list_out(p, at);
            if (after) { while (to < p->count && p->at[to].entry != after) to++; to++; }
            CHECK(put);
            if (to > p->count) { list_add(p, e.track); out->status = 400; return; } // that entry no longer exists
            memmove(p->at + to + 1, p->at + to, (size_t)(p->count - to) * sizeof *p->at);
            p->at[to] = e;
            p->count++;
        } else if (*entry) { CHECK(gone); list_out(p, at); }
        else if (strstr(path, "/items")) { CHECK(put || gone); if (gone) p->count = 0; else px_uri(p, q); }
        else if (gone) { list_free(p); return; }
        else { CHECK(put); if (param(q, "title", 0, v, sizeof v)) snprintf(p->title, sizeof p->title, "%.190s", v); }
        list_changed(p);
        say(l, "{'MediaContainer':{'size':0}}");
        return;
    }
    u32 n;
    if (sscanf(path, "/library/streams/%u", &n) == 1) {
        if (LYRICS_OF(n) == 2) { out->type = "text/plain"; say(l, "Only text\nno times\n"); return; }
        say(l, "{'MediaContainer':{'size':1,'Lyrics':[{'timed':true,'Line':[{'Span':[{'startOffset':500,'text':'First line \xc3\xa4'}]},"
            "{'Span':[{'startOffset':1250,'text':'Second '},{'startOffset':1300,'text':'\\\"line\\\"'}]}]}]}}");
        return;
    }
    bool sound = !strncmp(path, "/library/parts/", 15) ||
        !strncmp(path, "/music/:/transcode/universal/start.mp3?", 39), photo = !strncmp(path, "/photo/:/transcode?", 19) || strstr(path, "/thumb/");
    if (sound || photo) {
        bool small = strstr(path, "transcode") != NULL;
        if (sound && small) CHECK(param(q, "path", 0, v, sizeof v) && sscanf(v, "/library/metadata/%u", &n) == 1 && n >= 1000 && n < 1300 &&
            number(q, "musicBitrate", 0));
        if (photo && small) CHECK(param(q, "url", 0, v, sizeof v) && *v == '/' && number(q, "width", 0));
        say(l, "%s", sound ? small ? "ID3" : "fLaC" : "JPEG");
        while (l->size < (small ? 2000u : 5000u)) so_line_add(l, "0123456789abcdef");
        out->type = sound ? "audio/flac" : "image/jpeg";
        return;
    }
    if (sscanf(path, "/library/metadata/%39[^/?]", id) == 1 && get) {
        u32 t = index_of('t', id), a = index_of('a', id);
        if (t == NONE && a == NONE) { out->status = 404; return; }
        say(l, "{'MediaContainer':{'size':1,'Metadata':[");
        if (t != NONE) px_item(l, 't', t, 0); else for (u32 i = a * 10; i < a * 10 + 10; i++) if (i >= sim.first) px_item(l, 't', i, 0);
        say(l, "]}}");
        return;
    }
    out->status = 404;
}

// ---- Requests and answers ----
static void sim_send(const sim_reply *r) {
    char total[16], date[40];
    if (getenv("TRACE")) fprintf(stderr, "   answer to %llu: %d %d %.*s\n", (unsigned long long)r->id, r->problem, r->status,
        (int)SO_MIN(r->size, (u32)atoi(getenv("TRACE"))), r->body ? r->body : "");
    snprintf(date, sizeof date, "Thu, 24 Dec 2026 08:%02u:%02u GMT", sim.library / 60, sim.library % 60); // Jellyfin: the time of the last change
    snprintf(total, sizeof total, "%u", r->total);
    if (r->problem) { so_net_done(r->net, r->id, r->problem); return; }
    const char *own = sim.page || sim.type == SOTTO_SOURCE_NAVIDROME ? NULL : sim.type == SOTTO_SOURCE_PLEX ? "X-Plex-Protocol" : "X-Response-Time-ms";
    so_net_head(r->net, r->id, r->status, (const char *const[]){ "Content-Type", r->type, "Date", date, own, "1.0", NULL });
    u32 half = r->size / 2;
    so_net_body(r->net, r->id, r->body, half);
    so_net_body(r->net, r->id, r->body + half, r->size - half);
    so_net_done(r->net, r->id, SOTTO_OK);
}
static inline void sim_give(u32 i) { sim_reply r = sim.waiting[i]; sim.waiting[i] = sim.waiting[--sim.held]; sim_send(&r); so_free(r.body); }

static void sim_http(void *user, const sotto_request *r) {
    client *c = user;
    so_fail_alloc(0);
    char host[200] = "";
    so_line l = { 0 };
    sim_reply out = { .net = c->net, .id = r->id, .status = 200, .type = "application/json" };
    sscanf(r->url, "%*[a-z]://%199[^/?]", host);
    const char *path = strstr(r->url, "://") + 3 + strlen(host), *q = strchr(path, '?');
    q = q ? q + 1 : "";
    sim.answered++;
    if (!strncmp(path, "/under/a/proxy", 14)) path += 14;
    if (sim.away) out.problem = SOTTO_NO_CONNECTION;
    else if (sim.page) { out.status = sim.refuse; out.type = "text/html"; so_line_add(&l, sim.page); }
    else if (sim.refuse && sim.type == SOTTO_SOURCE_NAVIDROME)
        say(&l, "{'subsonic-response':{'status':'failed','version':'1.16.1','error':{'code':%d,'message':'no'}}}", sim.refuse == 404 ? 70 : sim.refuse);
    else if (sim.refuse) out.status = sim.refuse;
    else if (sim.type == SOTTO_SOURCE_NAVIDROME) sub_answer(r, path, q, &out, &l);
    else if (sim.type == SOTTO_SOURCE_JELLYFIN) jf_answer(r, path, q, &out, &l);
    else px_answer(r, host, path, q, &out, &l);
    out.size = l.size;
    out.body = so_line_take(&l);
    if (sim.twist) sim.twist(&out);
    if (sim.hold && sim.held < SIM_WAITING) { sim.waiting[sim.held++] = out; return; }
    sim_send(&out);
    so_free(out.body);
}
static void sim_cancel(void *user, uint64_t id) {
    client *c = user;
    for (u32 i = 0; i < sim.held; i++) if (sim.waiting[i].net == c->net && sim.waiting[i].id == id) {
        so_free(sim.waiting[i].body);
        sim.waiting[i] = sim.waiting[--sim.held];
        return;
    }
}
static sotto_host sim_host(client *c) { return (sotto_host){ .user = c, .http = sim_http, .http_cancel = sim_cancel }; }
#endif
