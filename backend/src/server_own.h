// Shared by server.c, server_send.c, server_sign_in.c, subsonic.c, jellyfin.c, plex.c and hifi.c only.
#ifndef SO_SERVER_OWN_H
#define SO_SERVER_OWN_H
#include "server.h"

#if defined(SO_TEST)
extern double so_test_skip; extern bool so_test_still; // see net.c
#define so_now() ((so_test_still ? 0 : so_now()) + so_test_skip)
#endif
#if defined(SO_TEST)
extern u32 so_test_page;
#define SO_PAGE so_test_page
#else
#define SO_PAGE 500
#endif
#define SO_MOST_AT_ONCE 100  // likes or plays in one request
#define SO_MOST_ROWS 5000000 // stops at a server that never ends a list
#define SO_CLIENT "Sotto"
#define SO_CLIENT_VERSION "0.1"

// A list of keys. bad: one is missing, as there was no memory. It must not be taken for a key that is gone.
typedef struct so_keys { so_pool *pool; const char **at; u32 count, room; bool bad; } so_keys;
bool so_keys_add(so_keys *k, so_str key);
void so_keys_free(so_keys *k);
bool so_keys_same(const so_keys *a, const so_keys *b);
void so_keys_once(so_keys *k);

// ---- One request whose answer is JSON ----
typedef struct so_op so_op;
typedef struct so_ops { so_net *net; so_op *first; const char *const *headers; } so_ops;
struct so_op {
    so_op *next;
    so_ops *all;
    void *owner;               // so_server or so_sign_in
    void *arg;                 // freed with so_free unless the owner takes it and sets it to NULL
    so_keys keys;
    u64 request;
    so_json_rows rows;
    void (*row)(so_op *op, so_str array, so_json *j);
    // rest: the answer without the entries that went to row. It can be read when problem is SOTTO_OK.
    void (*end)(so_op *op, i32 problem, so_json *rest, const so_answer *a);
    const char *names;         // the arrays whose entries go to row, see so_json_rows. NULL: none
    bool once;                 // must not be carried out twice
    bool fresh;                // depends on what was read just before: after a failure it is not sent again, but read and made anew
    bool quick;                // only an attempt: gives up after ten seconds and is not repeated
    u32 step, from, count, seen;
    double since;
    bool busy, dead;
};
// Starts a request. Copies how, and frees url and body; body NULL: none. false: no memory, also when url is NULL. Then
// end is not called.
bool so_op_go(so_ops *all, const so_op *how, const char *method, char *url, char *body, const char *type);
void so_ops_cancel(so_ops *all);

// ---- Reading entries through a table ----
typedef struct so_room { char *at; size_t left; } so_room; // for texts with escapes
typedef enum so_how { SO_TEXT, SO_INT, SO_LONG, SO_SECONDS, SO_TICKS, SO_FLOAT, SO_DATE, SO_THERE /* i32: 1 when it is there and not empty */, SO_YES,
    SO_INTO } so_how;
typedef struct so_field { so_str name; so_how how; u32 at; void (*into)(void *to, so_json *j, so_room *room); } so_field;
i64 so_read_date(so_str t);                               // 0: not a date
void so_read(so_json *j, const so_field *fields, u32 count, void *to, so_room *room);
so_str so_read_names(so_json *j, so_room *room, so_str key); // [{key: "a"}, ...] or ["a", ...], with \x1f between them
so_str so_first_of(so_str names);

typedef struct so_item {       // a track, an album or a playlist
    so_track_in t;             // t.key, t.title, t.added, t.liked and so on are used for all of them
    so_str changed, image;
    u32 count;
    i32 fixed;                 // a playlist that cannot be edited
    i32 mine;                  // one that the user may delete
    so_str entry;              // the id of an entry of a playlist
    so_str part;               // where the file is
} so_item;
so_item so_item_new(void);

void so_codec(sotto_format *f, so_str name);

// ---- Sync ----
typedef enum so_step { SO_STEP_CHECK, SO_STEP_ALBUMS, SO_STEP_TRACKS, SO_STEP_ONE_BY_ONE /* the tracks of album number from */, SO_STEP_PLAYLISTS } so_step;
typedef struct so_album_of { const char *key, *label, *sort, *mb, *cover, *genre; i64 added; i32 liked; u32 discs; bool compilation; } so_album_of;
// A playlist on the server. base: its tracks at the last sync, as in so_playlist_base. ours: it may be the new playlist
// that is being created from here.
typedef struct so_playlist_of { const char *key, *title, *changed, *base; bool can_edit, wanted, ours; } so_playlist_of;
typedef struct so_playlists { so_pool *pool; so_playlist_of *at; u32 count, room; } so_playlists;
typedef struct so_mark { char *library; u64 likes; u32 tracks; so_playlists playlists; } so_mark; // what the last sync saw

typedef struct so_sync {
    bool running, thorough, begun, more, unsure; // unsure: the music on the server kept changing while it was read
    bool all;                  // the tracks are read too, not only likes and playlists
    so_step step;
    // open: running requests; lost: broken connections; moves: changes to another address.
    u32 open, next, page, window, total, seen, passes, lost, moves;
    // What the check found
    char *library, *before;    // library: a text that changes when the music does. before: the same from before the tracks were read
    u32 tracks;                // 0: not known
    bool scanning, poor;       // poor: memory ran out, so something is missing
    so_keys liked[2];          // tracks, albums
    so_playlists playlists;
    // Of the albums
    so_pool *pool;
    so_album_of *albums;
    u32 album_count, album_room, *slots, slot_mask;
} so_sync;

// ---- What waits to be sent ----
typedef enum so_do { SO_DO_LIKE, SO_DO_PLAYED, SO_DO_PLAYLIST, SO_DO_GONE } so_do;
typedef struct so_todo {
    struct so_todo *next;
    u32 what, kind;
    bool on, sending;
    i64 when;
    char *key, *title, *base;
    // The tracks that were sent last, written as in base. The server may have them although no answer came. NULL: never
    // sent.
    char *tried;
    so_keys tracks;
    // For a new playlist: its title when it was last requested. The server may have created it although no answer came.
    char *asked;
    bool has_tracks;
    bool begun;                // the list on the server was emptied to fill it again: nobody else removed what is missing
    u32 tries, heard;          // how often the server refused it, and v->heard at the last refusal
    void (*made)(void *user, so_str key);
    void *user;
} so_todo;

typedef struct so_protocol {
    // For so_server_online. Only then are find and look there, and none of the functions from lists to playlist_gone that
    // read or change something.
    bool online;
    bool (*find)(so_server *v, const char *text);     // its requests are in v->find_ops, which the next search cancels
    bool (*look)(so_server *v, u32 kind, const char *key, char *name); // name: the arg of its request, for so_look_failed
    bool (*open)(so_server *v);                       // makes v->headers from the login
    bool (*lists)(so_server *v, so_ops *all);         // asks for all playlists: so_sync_playlist for each, then so_sync_ended
    // Fills v->sync.library and what else the check finds. Counts its requests in v->sync.open and calls so_sync_ended
    // for each.
    bool (*check)(so_server *v);
    bool by_album;                                    // old servers find no tracks with an empty search: then the tracks are read album by album
    bool (*page)(so_server *v, so_step step, u32 from, u32 count); // calls so_sync_ended when it is done
    char *(*track_url)(so_server *v, const char *track, u32 kbps);
    char *(*cover_url)(so_server *v, const char *cover, u32 side);
    bool (*lyrics)(so_server *v, const char *track, void *ask);    // calls so_lyrics_got
    // Each of these ends with so_sent.
    bool (*like)(so_server *v, const so_todo *t);
    bool (*played)(so_server *v, const so_todo *t);
    bool (*playlist_read)(so_server *v, const char *key);          // calls so_playlist_got
    bool (*playlist_write)(so_server *v, const char *key /* NULL: new */, const char *title, const so_keys *tracks /* NULL: as they are */, const so_keys *was);
    bool (*playlist_gone)(so_server *v, const char *key);
} so_protocol;
extern const so_protocol so_subsonic, so_jellyfin, so_plex, so_hifi;

struct so_server {
    so_ops ops, sync_ops, find_ops; // sync_ops: requests of the sync. find_ops: of a search. ops: all others
    char *find; u64 find_later; // the last text that was searched for, and the timer that starts the search
    so_keys looked;            // the albums and artists that so_server_look has got, or is getting
    so_net *net;
    so_login login;
    so_server_env env;
    const so_protocol *how;
    const char *headers[24];
    char *held[4];             // texts that the headers point to
    so_sync sync;
    so_mark mark;
    char *mark_text;
    so_todo *todo, *sent;      // sent: what was sent while a sync runs. It wins over what that sync reads
    // batch: how many entries of todo the running request covers, set by the protocol. most: the largest number
    // allowed, which is lowered when a request is refused.
    u32 batch, most;
    // The playlist that is being sent, as it is on the server: its tracks, and the ids of its entries if the server has
    // them.
    so_keys now_tracks, now_entries;
    so_keys merged;
    so_keys found;             // playlists on the server that may be the new one, which was requested before
    bool put_in;               // tracks missing in that playlist were added at its end
    u32 steps;                 // how many more requests may be sent for that playlist, on servers that need several
    u64 later;
    u32 waits;                 // how often sending has failed in a row
    u32 heard;                 // counts good answers
    bool quiet;                // nothing more is sent, see so_server_quiet
    bool renewed;              // the token was replaced after the running request was sent
    char *lyrics_at;           // Plex only: the address of the lyrics between the two requests that find them
    char room[65536];
};

void so_sync_ended(so_op *op, i32 problem, u32 total);                 // total: the number of all entries, or 0 if unknown. v may be gone afterwards
void so_sync_album(so_server *v, const so_item *i);
// Also fills in what only its album knows. Must be the last thing that a row does.
void so_sync_track(so_op *op, so_item *i);
void so_sync_playlist(so_op *op, const so_item *i);                    // one playlist of the list
void so_sync_entries(so_server *v, u32 index, const so_keys *tracks);  // the tracks of playlist number index
void so_sync_library(so_server *v, so_str text, u32 tracks);           // called by check
const char *so_sync_known(const so_server *v);                         // the same text from when the tracks were last read; "" if never
void so_sent(so_server *v, i32 problem, so_str made);                  // made: the key of a new playlist
void so_playlist_begun(so_server *v, so_str key);                      // the new playlist exists, but has only some of its tracks
void so_playlist_emptied(so_server *v);                                // must be called before the playlist is emptied
bool so_keys_missing(const so_keys *wanted, const so_keys *there, so_keys *out); // false: no memory
void so_playlist_got(so_server *v, i32 problem);                       // v->now_tracks is filled
void so_lists_found(so_server *v, i32 problem);
// p was found by a sync. true: it may be the new playlist that is being created from here, which will be known later.
// If a new playlist that waits to be requested again matches it, that one gets the key of p, and the result is false.
bool so_playlist_ours(so_server *v, so_playlist_of *p, const so_keys *tracks);
// Returns the state of the like: a change that waits or was just sent wins over of_server.
i32 so_pending_like(const so_server *v, u32 kind, so_str key, i32 of_server);
int so_pending_playlist(const so_server *v, const char *key);          // -1, SO_DO_PLAYLIST or SO_DO_GONE
void so_pending_forget(so_server *v);                                  // forgets what was sent during the sync
void so_pending_free(so_server *v);
void so_pending_go(so_server *v);                                      // sends what waits, if anything
char *so_playlist_base(const so_keys *tracks);                         // the tracks as 8 hex digits each, to compare lists later
bool so_pending_lists(so_server *v, so_playlists *now);
bool so_add_playlist(so_playlists *p, so_str key, so_str title, so_str changed, so_str base, bool can_edit);
so_playlist_of *so_find_playlist(so_playlists *p, const char *key);
void so_look_failed(so_server *v, const char *name);                   // it may be asked for again
void so_lyrics_got(void *ask, i32 problem, so_str lrc);
void so_lrc_line(so_line *l, i64 ms, so_str text);                     // ms < 0: a line without a time

// ---- Sign-in ----
struct so_sign_in {
    so_ops ops;
    so_net *net;
    u32 type;
    char *user, *password;     // the password is wiped as soon as it is no longer needed
    so_login login;
    so_sign_in_code code;
    so_signed_in done;
    void *user_data;
    // The addresses where the server may be, best first. All are asked at once, with a request that contains no secret.
    struct { char *address; i32 problem; bool answered, good; } place[8];
    u32 places;
    const char *probe;                                                 // the path of that request
    bool locked;                                                       // the server may refuse it with 401, and is_server looks at that too
    bool (*is_server)(so_sign_in *g, so_json *j, const so_answer *a);  // does this answer come from a server of the right kind?
    void (*found)(so_sign_in *g);                                      // called when g->login.address is set
    u64 later;
    void (*then)(void *g);
    double until;
    char *secret, *link;       // for signing in with a code
    const char *headers[24];
    char *held[4];
};
void so_sign_in_look(so_sign_in *g);                                   // asks all addresses
void so_sign_in_wait(so_sign_in *g, u32 ms, void (*then)(void *g));
void so_sign_in_end(so_sign_in *g, i32 problem);                       // g may be gone afterwards
void so_sign_in_wipe(so_sign_in *g);
bool so_set(char **to, so_str text);                                   // replaces a text
void so_subsonic_start(so_sign_in *g);
void so_jellyfin_start(so_sign_in *g);
void so_plex_start(so_sign_in *g);
void so_hifi_start(so_sign_in *g);
#endif
