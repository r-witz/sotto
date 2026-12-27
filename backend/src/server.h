// One interface to music servers: Navidrome and others that speak Subsonic with OpenSubsonic, Jellyfin, Plex, hifi-api. It signs
// in, syncs the library, sends what the user changes and gives the addresses of tracks and covers. It does not store
// anything itself. What each server needs is in docs/servers.md.
// All calls and callbacks happen on the thread of so_net_turn, and none of them waits. so_server_free may be called
// inside env.end, and so_sign_in_free inside done.
#ifndef SO_SERVER_H
#define SO_SERVER_H
#include "base.h"
#include "net.h"
#include "library.h"

typedef struct so_login {
    u32 type;
    char *address, *user, *token /* never the password */, *user_id, *name, *device_id, *section /* the music library, where there are several */;
    char *server;            // the id of the server; "" if it has none (Subsonic)
    char *others;            // other addresses of the same server, best first, separated by spaces: tried when address does not answer
    char *device;            // the name of this device
} so_login;
void so_login_free(so_login *g);
i32 so_login_write(const so_login *g, char **out);         // one line of text for secret_set; free it with so_free
i32 so_login_read(const char *text, so_login *out);

typedef struct so_sign_in so_sign_in;                      // one attempt to sign in

// The kinds of servers: one row for each number of sotto_source_type after SOTTO_SOURCE_LOCAL, without a gap. A new
// kind needs a row in server.c, a file with its so_protocol, and its number in sotto.h.
typedef struct so_service {
    // Part of the names of its folders and secrets on the disk, so it never changes. Without a "-".
    const char *name;
    const char *port;                                      // the usual port of such servers, ":4533" say; NULL: the user types no address
    void (*sign_in)(so_sign_in *g);
    const struct so_protocol *how;
} so_service;
const so_service *so_service_of(u32 type);                 // NULL: no source, local files, or an unknown number
enum { SO_FIRST_SERVICE = SOTTO_SOURCE_LOCAL + 1 };        // for (u32 type = SO_FIRST_SERVICE; so_service_of(type); type++)

typedef void (*so_signed_in)(void *user, i32 problem, const so_login *login);   // called once, at the end
typedef void (*so_sign_in_code)(void *user, const char *code, const char *link);
// For hifi-api the password is its key, or empty. Without a user, the password is an API key for Subsonic, and Jellyfin signs in with a code. Plex always uses a code.
// NULL: no memory.
so_sign_in *so_sign_in_new(so_net *net, u32 type, const char *address, const char *user, const char *password, const char *device_name, const char *device_id,
    so_sign_in_code code, so_signed_in done, void *user_data);
void so_sign_in_free(so_sign_in *g);                       // also stops it

// A problem for env.end: all went well, but the music on the server was changing meanwhile. Nothing may be removed from
// the library, and the next sync reads everything again.
#define SO_SYNC_AGAIN 1

typedef struct so_server so_server;
typedef struct so_server_env {                             // receives the music. Each call may take the lock of the library
    void *user;
    void (*begin)(void *user, bool whole);
    void (*tracks)(void *user, const so_track_in *t, u32 count);
    void (*album)(void *user, so_str key, i32 liked, i64 added);                  // after its tracks
    void (*playlist)(void *user, so_str key, so_str title, const so_str *tracks, u32 count, bool can_edit); // a new or changed one
    void (*progress)(void *user, u32 done, u32 total);
    void (*end)(void *user, i32 problem);
    // From here to anew: may be NULL. Without `likes`, a like that changed elsewhere makes the sync read all tracks
    // again.
    void (*likes)(void *user, u32 kind, const so_str *keys, u32 count);           // the keys of all liked tracks or albums; all others are not liked
    // The keys of all playlists; all others are gone. One that was not passed to `playlist` has not changed.
    void (*playlists)(void *user, const so_str *keys, u32 count);
    // The new playlist `name` (see so_server_playlist) is on the server now, with this key.
    void (*made)(void *user, so_str name, so_str key);
    // so_server_waiting and so_server_mark have changed and should be saved.
    void (*changed)(void *user);
    void (*save)(void *user);                                                     // the same, but they must be on the disk when this returns
    // After a restart: what has become of the new playlist `name`? The answer is allocated with so_alloc; NULL: no
    // memory.
    //   name          it is still new
    //   another key   the server gave it this key
    //   "-"           it was deleted
    //   ""            unknown, because an older state of the library is in use, which may give the same name to another
    //                 playlist
    char *(*who)(void *user, const char *name);
    // The playlist with this key was changed here and deleted on the server. The last action of the user wins: pass it
    // as a new playlist.
    void (*anew)(void *user, so_str key);
    // Does the library know this track? If not, its absence in a playlist does not mean that the user removed it. NULL:
    // it knows all.
    bool (*knows)(void *user, so_str track);
} so_server_env;
so_server *so_server_new(so_net *net, const so_login *login, const so_server_env *env);
// Gives a server a new token, or a new address of the same server, for the same account. Then call so_streams_retry.
// SOTTO_BAD_ARGUMENT: another type, server or account. The server is compared if both logins have its id; Subsonic has
// none, so there the address is taken as given. The account is compared by user_id, or else by user, ignoring case.
// SOTTO_NO_MEMORY: the old login stays in use.
// A running sync is cancelled, and end is not called. What waits is sent with the new token. The pointer from
// so_server_headers stays valid, but the texts behind it change, so they may only be read on the thread of so_net_turn
// (as streams do).
i32 so_server_login(so_server *v, const so_login *login);
// Close in this order: every ae_io, so_streams_close, so_server_free, so_net_free, so_curl_free. The url function and
// the headers of so_stream_from may point into the server.
void so_server_free(so_server *v);
// Starts a sync. last: the mark (so_server_mark) from after the previous sync. If nothing has changed since, only end
// is called.
// so_server_known gives the mark without a sync. It is needed for changes that are made before the first sync, as a
// playlist is compared with what it was at the mark.
void so_server_known(so_server *v, const char *last);
void so_server_sync(so_server *v, const char *last, bool thorough);
const char *so_server_mark(so_server *v);                  // valid until the next call
void so_server_cancel(so_server *v);                       // cancels the sync; end is not called
// Addresses that include what the server needs to let the request in. Free them with so_free. kbps 0: the file as it
// is.
char *so_server_track_url(so_server *v, const char *track, u32 kbps);
char *so_server_cover_url(so_server *v, const char *cover, u32 side);
const char *const *so_server_headers(so_server *v);
const char *const *so_server_cover_headers(so_server *v);  // these for the address of a cover, which may be on another server
// true: this server has far too much music to sync, so tracks come into the library when somebody looks for them. Then
// - so_server_find searches for the text, a moment after the last call, and so_server_look gets the whole album or
//   artist with this key, once. What they find is given to env between begin and end;
// - a sync only asks whether the server is there;
// - likes, playlists and plays are not sent;
// - the address of a track is that of a manifest, see so_stream_from.
bool so_server_online(const so_server *v);
void so_server_find(so_server *v, const char *text);
void so_server_look(so_server *v, u32 kind, const char *key);
// Gives the lyrics as LRC, or as plain lines when they have no times.
void so_server_lyrics(so_server *v, const char *track, void (*done)(void *user, i32 problem, so_str lrc), void *user);
// Changes that the user made here. Without a connection they are kept and sent later; the caller saves
// so_server_waiting. A change that waits wins over what a sync reads.
void so_server_like(so_server *v, u32 kind, const char *key, bool liked);
void so_server_played(so_server *v, const char *track, i64 when);
// Creates or changes a playlist. title NULL: unchanged. tracks NULL: unchanged. If the playlist was changed on the
// server too, both changes are kept.
// key NULL: a new playlist. Better is a key that starts with "+", such as "+17": the name that the caller has for the
// new playlist. Later calls can use it, also after a restart, until env.made has given the key of the server.
void so_server_playlist(so_server *v, const char *key /* NULL: new */, const char *title, const char *const *tracks, u32 count,
    void (*made)(void *user, so_str key), void *user);
void so_server_playlist_gone(so_server *v, const char *key);
// Takes back a deletion that was not sent yet. true: done, and the whole playlist must be passed again. false: it is
// too late.
bool so_server_playlist_back(so_server *v, const char *key);
// For closing: from now on changes are not sent, only kept for so_server_waiting, until the next sync if there is one.
void so_server_quiet(so_server *v);
i32 so_server_waiting(so_server *v, u8 **out, size_t *size); // so_free
i32 so_server_resume(so_server *v, const void *bytes, size_t size);
#endif
