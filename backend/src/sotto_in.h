// Shared by the sotto*.c files only: the state of the whole library, and who may touch what.
//
// Locks, in the order in which they are taken:
//   order     Held while something starts to play and while the source changes, so that a queue never gets tracks of
//             the source before. Never taken in a callback.
//   writing   Held while files are written, for as long as the disk takes. Of the calls an app can make, only
//             sotto_rest and sotto_close take it.
//   next      Held by the thread that waits for `lock` in so_enter. It makes the waiting fair: a thread that gives
//             `lock` back and wants it again comes after the one that waits.
//   lock      Protects everything in struct sotto, the events, and every call to so_library_*. Held for microseconds;
//             nobody waits for anything while holding it.
//   job_lock  Protects the work that the threads of a scan hand to the helper thread. No other lock is taken together
//             with it.
//
// The player, the pictures, the scan and the net have locks of their own. They call back without holding them, so the
// callbacks may take `lock`. In return, none of their functions is called while `lock` is held. The host is never
// called while any lock is held.
//
// Threads: the core thread sleeps until there is something to do (a bit in todo, or a time that is reached) and then
// runs so_turn. In manual mode sotto_pump runs it instead. Servers, signing in, changes of source and saving are only
// touched there. Scans, pictures and measuring have threads of their own while there is work.
#ifndef SO_SOTTO_IN_H
#define SO_SOTTO_IN_H
#include "base.h"
#include "files.h"
#include "library.h"
#include "net.h"
#include "pictures.h"
#include "player.h"
#include "scan.h"
#include "server.h"
#include "stream.h"
#include "store.h"
#include "tags.h"

// A hash table for blocks that are also in a list, which keeps their order. The link is the first member of each block.
typedef struct so_link { struct so_link *same; u64 hash; } so_link;
typedef struct so_table { so_link **slots; u32 mask, count; } so_table;

// The lyrics of one track. state: 1 the text is there, 0 not yet, or a problem that came up at the time `at`.
typedef struct so_words { struct so_place *place; sotto_id track; so_lyrics text; i32 state; double at; } so_words;
// A file of a server, in one quality. The hash of the link is the name of the stream. size is an estimate.
typedef struct so_wanted {
    so_link link; struct so_wanted *next; struct so_place *place; const char *key; u32 kbps; sotto_id track; u64 size /* about */; bool keep;
    u32 removal;                    // the download was removed by this one (see so_keep), which can still be undone. 0: it was not
} so_wanted;
typedef struct so_changed { so_change_type type; u32 kind; sotto_id id; const char *key; } so_changed;
// One source: its library, and its server if it has one. After a change of source the old place stays until the app has
// read SOTTO_EVENT_SOURCE and nobody works with it any more.
typedef struct so_place {
    struct so_place *next;
    sotto *home;
    u32 refs;                       // how many still use it; it is closed only at 0
    // read: the app has read SOTTO_EVENT_SOURCE, so it no longer uses texts of this place. forget: delete its folder
    // when it is closed.
    bool read, forget;
    // Why the folder for downloads could not be made (a full disk, or a disk that is not plugged in), or 0. Unless it
    // is 0, nobody can tell which downloads are here.
    i32 away;
    sotto_list *here; u32 looked;   // the downloads whose files are checked after opening, and how many were checked so far
    bool unsaved;                   // what waits for the server has changed since it was saved last
    bool waits;                     // something waits for the server
    u32 type;
    char *folder;                   // the name of its folder in data_folder and cache_folder
    u64 seed;                       // makes the keys of pictures different for every source
    so_library *library;
    so_login login;
    so_server *server;
    so_streams *streams;
    bool connected;
    // For connected: when the server last answered, since when it does not (0: it does), and how many syncs in a row
    // have failed for lack of a connection.
    double answered_at, lost_at; u32 lost;
    so_import *import;              // not NULL while a scan or a sync runs
    bool import_failed;             // something did not get into the import, so nothing may be removed at its end
    // The library was damaged, and not all of the music is known. Until a whole import has ended well, nothing that the
    // library does not know may be deleted or forgotten.
    bool rebuilt;
    // Likes, playlists and plays are also in a second file: up to which change, and when it was written.
    u64 copied; double copied_at;
    bool save_soon;                 // write a new snapshot soon; from then on there are two copies of everything
    so_words **words; u32 word_count, word_room;
    so_wanted *wanted;              // never freed before the place, as streams point to them. A new one goes in front
    so_table wanted_by_name;
    // What the server has to hear. changes: not given to it yet. told: given to it, but its list of what waits is not
    // saved yet. Until it is, both are also in the note "untold" of the library, in the same group as the change
    // itself. So the app still knows what to send, whenever it is killed.
    so_changed *changes, *told; u32 change_count, change_room, told_count, told_room, telling;
    bool untold;                    // the note "untold" is not up to date
    so_pool *untold_keys;           // the keys of changes that were read from that note
    // For so_server_find and so_server_look: the text that the app searched for last (NULL: the server has it), and what
    // the app has opened since.
    char *find;
    struct { u32 kind; const char *key; } *looks; u32 look_count, look_room;
} so_place;

// A library that was replaced by a newly opened one, see so_mend_turn. read: as in so_place.
typedef struct so_dead { struct so_dead *next; so_library *library; bool read; } so_dead;

// A setting. The first letter of key is its group, see sotto.c.
typedef struct so_setting { so_link link; struct so_setting *next, *before; const char *key; char *value; u32 size; bool pooled; } so_setting;

enum {
    DO_SWITCH = 1,
    DO_SCAN = 2,
    DO_SCAN_OVER = 4,
    DO_CLOSE = 8,
    DO_CHANGES = 16,
    DO_SAVE_PLAYER = 32,
    DO_SIGN_IN = 64,
    DO_FETCH = 128,
    DO_WAITING = 256,
    DO_LYRICS = 512,
    DO_MEASURE = 1024,
    DO_DELETE = 2048,
    DO_SIGN_OUT = 4096,
    DO_PREFETCH = 8192,
    DO_INDEX = 16384,
    DO_FILES = 32768,
    DO_REST = 65536,
    DO_FIND = 131072,
    DO_LOOK = 1 << 30 /* only at the times below */
};
#if defined(__ANDROID__) || (defined(__APPLE__) && defined(__arm64__) && defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__))
#define SO_SCAN_THREADS 2u
#define SO_PICTURE_THREADS 2u
#define SO_PICTURE_MEMORY (24u << 20)
#else
#define SO_SCAN_THREADS 8u
#define SO_PICTURE_THREADS 3u
#define SO_PICTURE_MEMORY (64u << 20)
#endif

typedef struct so_fetch { struct so_fetch *next; sotto *home; u64 key, source; u32 side; char *from; } so_fetch;
#define SO_EVENTS_EACH 24           // most events of one type with different ids; one more, and they become one event with id 0
#define SO_UNDO 32

struct sotto {
    // These do not change after sotto_open.
    sotto_host host;
    const sotto_files *files;
    char *data_folder, *cache_folder, *device_name;
    const char *device_id;
    bool manual, silent;
    u32 threads;
    u64 cache_bytes, picture_memory;
    so_cache *cache;
    so_pictures *pictures;
    so_player *player;
    so_thread core;
    bool core_runs;

    so_mutex order, writing, next, lock;
    // More wakes the core thread; rested wakes sotto_rest, which waits until the core thread has seen DO_REST.
    so_cond more, rested;
    u32 todo, rests;
    u32 commits_failed; // in a row
    bool changed;       // something that must be reported when it cannot be saved
    double commit_at, rescan_at, scan_told_at, library_told_at, keep_told_at; // 0: not planned

    sotto_event events[SOTTO_EVENT_COVERS * SO_EVENTS_EACH]; // SOTTO_EVENT_COVERS is the last type
    u32 event_count;
    bool woken, wake_due;           // woken: the host was called and has not read all events yet. wake_due: so_leave calls it

    so_store *store;                // what belongs to the app and not to one source
    so_setting *settings, *last_setting; // in the order in which they came
    so_table settings_by_key;
    u64 setting_bytes;
    bool copy_due;                  // the second copy of the settings on the disk is out of date
    i32 to_tell;                    // a problem for the next turn, see so_tell
    bool compact_soon;
    so_pool *pool;                  // text that is valid until sotto_close
    sotto_sound sound;
    bool metered;

    so_place *place, *old;          // the source in use, and earlier ones that are not closed yet
    so_dead *dead;                  // replaced libraries, whose texts the app may still show
    double mend_at, mend_wait;      // when a library that ran out of memory may be opened again, and how long to wait after that
    u32 want_type; bool want_switch;
    u32 chosen;                     // the source that the app chose while a finished sign-in was being saved; 0: none
    sotto_id heard;                 // the track being heard

    // While a scan runs with threads: they have a low priority, and one that is suspended while it holds `lock` would
    // hold everybody up. So they hand their results to the helper thread, which has a normal priority, and wait.
    struct so_job *jobs;
    so_mutex job_lock;
    so_cond job_more, job_done;
    so_thread helper;
    bool helps, helper_over;

    so_scan *scan;                  // changed by the core thread only; other threads read it with the lock
    so_place *scan_place;
    bool scan_wanted, scan_thorough, scan_is_thorough;
    // Written with so_flag while holding the lock; the threads of the scan read it without the lock.
    bool scan_stopped;
    sotto_scan_state scan_state;
    // The counts of the scans that ended just before the one that runs, without a pause between them. The user sees all
    // of them as one scan.
    sotto_scan_state scan_before;
    i32 scan_problem;
    u32 scan_again;                 // ms until files that were still changing are read again; 0: there are none

    so_net *net;                    // made when a server is used for the first time
    so_curl *curl;
    so_sign_in *sign_in;
    struct { u32 type; char *address, *user, *password; } sign_in_wanted;
    bool sign_in_start, sign_in_stop;
    sotto_sign_in_state sign_in_state;
    so_fetch *fetches, *fetching; // pictures to ask for, and pictures asked for but not answered yet
    u32 sign_out, sign_out_begun;   // bits of source types; begun: the decision is on the disk
    double sign_out_until;          // until then unsent changes may still be sent, or when to try again after memory ran out
    bool quit;

    // measure: the app allows it. measuring: the thread runs. measure_ended: it is over and can be joined.
    // measure_more: tracks came in since it began.
    bool measure, measuring, measure_ended, measure_more;
    volatile bool measure_stop;     // written with the lock
    so_cond measure_wake;           // measure_stop is set
    so_thread measurer;

    // For this source only: a change of source empties it.
    struct { u32 number, inner; u8 what; u32 kind; sotto_id id; double until /* 0: no limit */; } undo[SO_UNDO];
    u32 undo_count;                 // the number given out last
    u32 removals;                   // the number of the last removal of downloads
    double undo_at;                 // when the next removal can no longer be undone, 0: there is none
};
enum { UNDO_LIBRARY = 1, UNDO_PLAYER, UNDO_DOWNLOAD };

// ---- sotto.c ----
so_link *so_table_at(const so_table *t, u64 hash);              // the first with this hash, or NULL
bool so_table_add(so_table *t, so_link *l);                     // false: no memory
void so_table_free(so_table *t);
void so_enter(sotto *s);
void so_leave(sotto *s);                                            // also wakes the host when there are new events
// From here to so_undo_number: with the lock.
void so_emit(sotto *s, u32 type, u32 kind, sotto_id id, i32 problem);
void so_poke(sotto *s, u32 todo);
// Sends SOTTO_EVENT_PROBLEM with SOTTO_NOTHING in the next turn; also works while the library is being opened.
void so_tell(sotto *s, i32 problem);
// Both plan a save, soon. After one that failed, the first waits for the next try, up to a minute, and nothing is reported
// if that fails too. The second is for what the user did: it is tried again soon, and SOTTO_EVENT_PROBLEM comes again.
void so_save_soon(sotto *s);
void so_changed_something(sotto *s);
const char *so_get_setting(sotto *s, char group, const char *key, u32 *size); // NULL: none
// A value of NULL deletes the setting. false: no memory, and the setting is as it was.
bool so_set_setting(sotto *s, char group, const char *key, const void *value, u32 size);
u32 so_undo_number(sotto *s, u8 what, u32 inner, u32 kind, sotto_id id);
void so_settle_metered(sotto *s, so_place *p);                      // without the lock
// The source in use, for work without the lock. Called with the lock; give the place back with so_drop.
so_place *so_hold(sotto *s);
void so_drop(so_place *p);                                          // takes the lock itself
char *so_join(const char *a, const char *b);                        // a/b, or a copy of a when b is NULL. so_free
// Takes tracks out of the queue that the library does not know. Without the lock.
void so_forget_lost(sotto *s);
void so_save_settings(sotto *s);                                    // at once, with a sync of the disk. Without the lock
// Does everything that is due; returns the ms until the next thing, -1: nothing is planned.
i32 so_turn(sotto *s);

// Shared by the files below only.
static inline so_place *place_of(void *user) { return user; }
void so_tell_progress(sotto *s, bool library);
void so_begin_import(so_place *p, bool whole);
void so_know_again(sotto *s, so_place *p);
void so_replaced(sotto *s, so_place *p, sotto_id id);
bool so_has_tracks(so_library *l);
void so_tell_covers(so_place *p);
bool so_end_import(so_place *p, i32 problem, bool ok);
void so_put_tracks(void *user, const so_track_in *t, u32 count);
void so_stream_changed(void *user, u64 name);
// Every kind of request tells here whether the server answered. silent: for how many ms it had not. On the core thread.
void so_heard_of(void *user, bool answered, double silent);
bool so_setting_is_of(const so_setting *t, char group, const char *folder);
i32 so_open_local(sotto *s, const char *path, const volatile bool *stop, ae_source **out);
void so_correct_length(so_place *p, sotto_id track, u32 told, const ae_source *source);

// ---- sotto_scan.c, sotto_places.c, sotto_server.c, sotto_measure.c. On the core thread, without the lock ----
i32 so_place_open(sotto *s, u32 type, so_place **out);
void so_place_close(so_place *p);
void so_place_leave(so_place *p);   // the app has changed to another place
void so_place_room(so_place *p);    // the disk was full and has room again: makes the folders that could not be made
void so_save_mine(so_place *p);     // holding `writing`, or when nobody else uses the place
bool so_need_net(sotto *s);
void so_scan_turn(sotto *s, u32 todo);
void so_mend_turn(sotto *s);        // opens a library again that takes no more changes because memory ran out
bool so_mend_waits(const sotto *s); // with the lock
void so_helper_stop(sotto *s);      // after the scan was freed
void so_server_turn(sotto *s, u32 todo);
void so_measure_turn(sotto *s);
void so_measure_stop(sotto *s); // from any thread, with the lock
void so_measure_end(sotto *s);
// For the player: opens a track of this source.
i32 so_place_sound(so_place *p, sotto_id track, const volatile bool *stop, so_sound_in *out);
sotto_list *so_tracks_of(so_library *l, u32 kind, sotto_id id);     // in the order of the album, playlist ... With the lock
// These take the lock themselves. A removal gives a number, and its files stay until it can no longer be undone.
u32 so_keep(sotto *s, u32 kind, sotto_id id, bool keep);
bool so_keep_again(sotto *s, u32 removal, u32 kind, sotto_id id);
void so_delete_removed(so_place *p, bool all);                      // on the core thread. all: also those that could still be undone
void so_make_room(sotto *s);                                        // with the lock: deletes them soon, as the disk is full
extern double so_removal_lasts;                                     // ms; tests make it short
void so_keep_state(sotto *s, u32 kind, sotto_id id, sotto_download_state *out);

void so_send_changes(sotto *s, so_place *p);                        // to the server
// Saves what the server has not been told yet, for the next start.
void so_save_waiting(sotto *s, so_place *p);
// With the lock: deletes the settings whose key ends with this name; NULL: the whole group.
void so_forget_settings(sotto *s, char group, const char *folder);

// ---- sotto_accounts.c. On the core thread, without the lock ----
char *so_account_secret(sotto *s, u32 type);                        // free it with so_forget_text. NULL: none
u64 so_account_seed(const so_login *g);                             // the same for the same account
void so_account_name(char out[48], const so_login *g);              // the name of the account's folders
void so_account_delete(sotto *s, const char *name, bool used);
// With the lock: whether an account of that type is signed in, and what is known of it.
bool so_known(sotto *s, u32 type, sotto_source *out);
// With the lock: a name that a server sent, as one clean line that stays valid. NULL: "".
const char *so_shown(sotto *s, const char *text);
bool so_place_known(sotto *s, u32 type);                            // with the lock: may this source be used without signing in
void so_sign_in_turn(sotto *s);
void so_sign_in_stop(sotto *s);
void so_sign_out_turn(sotto *s, bool closing);
void so_forget_rest(sotto *s);      // finishes a sign-out that was interrupted when the app stopped. Before a place is open
void so_tidy(sotto *s);             // deletes what cache_folder holds of accounts that are not in use, as all sources share it

// ---- sotto_calls.c ----
extern const so_player_env so_env_for_player;                       // all but its user

static inline void so_flag(volatile bool *flag, bool value) { __atomic_store_n(flag, value, __ATOMIC_RELAXED); }
static inline bool so_flagged(const volatile bool *flag) { return __atomic_load_n(flag, __ATOMIC_RELAXED); }
#endif
