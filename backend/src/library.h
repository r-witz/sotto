// The library of one source in memory, with everything the user changes in it. It is saved through store.h.
// The caller holds a lock around every call, except where a comment says otherwise. Only opening, writing and closing
// wait for the disk.
// Functions named like those of sotto.h do what is written there; only the differences are explained here.
#ifndef SO_LIBRARY_H
#define SO_LIBRARY_H
#include "base.h"
#include "store.h"
#include "../include/sotto.h"

typedef struct so_library so_library;
i32 so_library_open(const char *folder, bool saves_albums, so_library **out, so_store_report *report);
void so_library_close(so_library *l);      // commits once, without a sync. Writes a snapshot only when memory has something the store lacks
bool so_library_broken(const so_library *l); // memory ran out in the middle of an import: nothing changes any more until it is closed and opened again
// For a broken library, after so_library_write: its folder can be opened again, while its texts stay valid until it is
// closed. See so_store_leave.
bool so_library_leave(so_library *l);
void so_library_break(so_library *l); // as if memory had run out: it takes no more changes, and nothing is written
// These bring what was changed since the last call to the journal. so_library_group is called with the lock and only
// works in memory. so_library_write is called without the lock, on one thread at a time, while other calls go on. What
// so_store_write says about problems holds here too. so_library_commit does both, for closing.
void so_library_group(so_library *l);
i32 so_library_write(so_library *l, bool sync);
// True when the quick form of the snapshot could not be read (another version, or damage). Likes, playlists, pins,
// plays, dates and row numbers are there, but the music only comes back with an import of everything: start one at
// once. This stays true, even after a restart, until such an import has ended well.
bool so_library_rebuilt(const so_library *l);
// A second copy of what the user made (likes, playlists, pins, plays, searches, downloads and notes, with the names of
// what is in them), for a file beside the store. With it, none of this is lost when the file of the store is. The
// caller writes a new copy when so_library_mine_changes differs from its value at the last copy (0 when the program
// starts). Call _begin with the lock (it copies), _write without the lock (free the bytes with so_free), and _end with
// the lock, once the file is in its place.
typedef struct so_library_save so_library_save;
u64 so_library_mine_changes(const so_library *l);
so_library_save *so_library_mine_begin(so_library *l);
i32 so_library_mine_write(so_library_save *w, u8 **bytes, size_t *size);
void so_library_mine_end(so_library *l, so_library_save *w, bool written);
// Pass the copy right after opening, before any other call. Nothing happens when all of it is known already.
// so_library_lost: something could not be read, or there was nothing. When the newest file of the store is gone
// altogether, only the copy can show it.
// Up to its last change the copy is right, after that the journal. SOTTO_BAD_ARGUMENT: these bytes are not what was
// written, and nothing was changed.
bool so_library_lost(const so_library *l);
i32 so_library_mine_restore(so_library *l, const u8 *bytes, size_t size);
i32 so_library_commit(so_library *l, bool sync);
// Writes a new snapshot, when the journal has grown. Call _begin with the lock (it copies), _write without it, _end
// with it.
bool so_library_wants_save(const so_library *l);
so_library_save *so_library_save_begin(so_library *l);
i32 so_library_save_write(so_library_save *w);
void so_library_save_end(so_library *l, so_library_save *w);

// ---- Import, from a scan or a server ----
typedef struct so_track_in {
    so_str key;              // names the track in its source for ever: the path, or the id of the server
    so_str title, artist, artists /* \x1f between them */, album, album_artist, genre /* \x1f */, label;
    so_str sort_title, sort_artist, sort_album, sort_album_artist;
    so_str album_key, artist_key; // ids of the server; empty for files, whose albums are found from the texts, the folder and MusicBrainz ids
    so_str mb_track, mb_album, mb_album_artist;
    so_str cover;            // of the album: "" for none, "in" for inside this file, the path of a picture, or the id of the server
    u32 picture;             // differs when the picture does, whatever else changes in the file. 0: not known, then the size and date of the file count
    so_str lyrics;           // as found, or empty
    bool lyrics_elsewhere;   // the server has them
    u32 year, disc, discs, number, length_ms;
    bool compilation;
    bool here;               // the file is on this device
    sotto_format format;
    float track_gain, track_peak, album_gain, album_peak; // NAN: not known
    u64 size; i64 modified, added;  // added 0: now
    i32 plays; i64 last_played;     // of the server; -1 and 0: not known
    i32 liked;                      // of the server; -1: not known
} so_track_in;
// The number of the disc, for a folder of one disc inside that of the album: 2 for "CD2", "Disc Two - Live" or "Side
// B". 0: it is not such a folder.
u32 so_disc_folder(so_str name);
typedef struct so_import so_import;
// whole: at the end, tracks that were neither put nor kept are gone, if they are under one of the folders that were
// gone through (for a server: all of them).
so_import *so_import_begin(so_library *l, bool whole);
void so_import_by_key(so_import *m); // a key always stays with its music, so a track with a new key is new, whatever it looks like
u32 so_import_added(const so_import *m);                     // so far
void so_import_folder(so_import *m, so_str folder);          // it was gone through completely, with everything below it
void so_import_spare(so_import *m, so_str path);             // except this path and everything below it: that stays as it is
// True when a file with this size and date is known already. It is then kept as it is, and nothing else is needed.
bool so_import_keep(so_import *m, so_str key, u64 size, i64 modified);
i32 so_import_track(so_import *m, const so_track_in *t);     // new or changed. A moved file keeps its row when that is certain: see library_import.c
void so_import_playlist(so_import *m, so_str key, so_str title, const so_str *tracks, u32 count, bool can_edit);
void so_import_album(so_import *m, so_str key, i32 liked, i64 added); // servers: what an album has of its own
// Short answers of a server, also for an import that is not whole. They are applied at the end, and only when that is
// ok.
void so_import_likes(so_import *m, u32 kind, const so_str *keys, u32 count); // all liked tracks (or albums): the others are not liked
// Names all playlists of the server: the others are gone. One that is named, but was not passed to so_import_playlist,
// stays as it was.
void so_import_playlists(so_import *m, const so_str *keys, u32 count);
// What the user changes between one of these calls and the end wins over the call. Changes made earlier that have not
// reached the server yet are for the caller to leave out or put in. Playlists without a key, or with one that begins
// with "+", are not on a server yet and are never removed.
// The work of the end is done in steps of well under a millisecond: call so_import_step until it returns false, letting
// go of the lock in between, then so_import_end, which does what is left.
bool so_import_step(so_import *m, bool ok);
void so_import_end(so_import *m, bool ok, sotto_scan_state *counts); // ok false: what was put stays, and nothing is removed
// One import at a time. Playlists and albums of a server may come before their tracks, because they are only looked at
// in the end. Other calls may be made between the so_import_* calls: lists show what is there so far. Albums are put
// together again in small steps.
void so_library_remove_folder(so_library *l, so_str folder);
// Is there a track below this folder? Looks at a few thousand rows from *row on, which is 1 for the first call; *row is
// 0 when there are no more.
bool so_library_knows_folder(so_library *l, so_str folder, u32 *row);

// ---- Rows, lists, home ----
// Every list and result is one block, freed with so_free. An album or artist that was joined to another gives the row
// of that one.
sotto_list *so_library_list(so_library *l, u32 what, u32 of, sotto_id id, u32 sort, u32 filter, const char *find);
sotto_list *so_library_most_played(so_library *l, sotto_id artist, u32 limit);
sotto_list *so_library_similar(so_library *l, u32 kind, sotto_id id, u32 limit);
u64 so_library_length_of(so_library *l, const sotto_id *tracks, u32 count);
// For sotto_get_marks, in slices: looks at the ids between from and to. out has `found` marks already. Returns how many it
// has now.
u32 so_library_marks(so_library *l, u32 kind, const sotto_id *ids, u32 from, u32 to, u32 sort, sotto_mark *out, u32 found, u32 most);
u32 so_library_tracks(so_library *l, const sotto_id *ids, u32 count, sotto_track *out);
void so_library_groups(so_library *l, const sotto_id *tracks, u32 count, u32 *artists, u32 *albums); // only these two for each track; 0: none, or not known
u32 so_library_albums(so_library *l, const sotto_id *ids, u32 count, sotto_album *out);
u32 so_library_artists(so_library *l, const sotto_id *ids, u32 count, sotto_artist *out);
u32 so_library_playlists(so_library *l, const sotto_id *ids, u32 count, sotto_playlist *out);
u32 so_library_tiles(so_library *l, u32 kind, const sotto_id *ids, u32 count, sotto_tile *out);
sotto_results *so_library_search(so_library *l, const char *text, u32 limit); // texts are still the whole lyrics, and times are not known
// Puts the lines and their times into the results. Parsing 50 songs takes a while, so this is done without the lock. NULL:
// no memory, and r is freed.
sotto_results *so_library_found_lines(sotto_results *r);
// After opening: puts a few rows at a time into the search index; false when nothing is left to do. Until then, a
// search first does all that is left.
bool so_library_work(so_library *l);
void so_library_answer_early(so_library *l);     // from now on a search does not wait: it answers with what is in the index
i32 so_library_answered_early(so_library *l);    // 1: still on, and there is more to index. -1: all is indexed now; said once. 0: not asked for
void so_library_remember_search(so_library *l, u32 kind, sotto_id id);
sotto_list *so_library_recent_searches(so_library *l);
sotto_list *so_library_pins(so_library *l);
sotto_list *so_library_recent(so_library *l, u32 limit);
sotto_list *so_library_home(so_library *l, u32 section, u32 limit, sotto_id playing_album);
void so_library_home_order(so_library *l, u8 section[4], u8 shown[4]);
void so_library_set_home_order(so_library *l, const u8 section[4], const u8 shown[4]);

// ---- Changes. They return a number for so_library_undo ----
bool so_library_undo(so_library *l, u32 change);
u32 so_library_like(so_library *l, u32 kind, sotto_id id, bool liked);
sotto_id so_library_new_playlist(so_library *l, const char *title);
u32 so_library_rename_playlist(so_library *l, sotto_id playlist, const char *title);
u32 so_library_delete_playlist(so_library *l, sotto_id playlist);
u32 so_library_playlist_add(so_library *l, sotto_id playlist, u32 kind, sotto_id id);
u32 so_library_playlist_remove(so_library *l, sotto_id playlist, u32 index, u32 count);
u32 so_library_playlist_move(so_library *l, sotto_id playlist, u32 from, u32 to);
u32 so_library_pin(so_library *l, u32 kind, sotto_id id, bool pinned);
u32 so_library_move_pin(so_library *l, u32 from, u32 to);
u32 so_library_forget_search(so_library *l, u32 kind, sotto_id id);
void so_library_played(so_library *l, sotto_id track, i64 when, bool counts);        // counts: it was heard long enough to be a play
void so_library_played_from(so_library *l, u32 kind, sotto_id id, i64 when);         // for so_library_recent
i64 so_library_last_from(const so_library *l, u32 kind, sotto_id id);                // when that was, for what is in so_library_recent; 0: not known
// changed hears of everything that must reach a server. It is called with the lock, from the functions above. NULL:
// nobody asks.
typedef enum so_change_type { SO_CHANGE_LIKE, SO_CHANGE_PLAYLIST_NEW, SO_CHANGE_PLAYLIST_TITLE, SO_CHANGE_PLAYLIST_TRACKS, SO_CHANGE_PLAYLIST_GONE,
    SO_CHANGE_PLAYED } so_change_type;
// before_group is called when the changes are about to become one group of the journal, or part of a snapshot: the time
// to set notes that belong to them. May be NULL.
void so_library_on_change(so_library *l, void (*changed)(void *user, so_change_type type, u32 kind, sotto_id id), void (*before_group)(void *user), void *user);
void so_library_playlist_key(so_library *l, sotto_id playlist, so_str key); // the id that the server gave to a new playlist
u32 so_library_playlist_of(const so_library *l, so_str key); // the reverse. Also finds one that was deleted here, while that can be undone. 0: none
bool so_library_playlist_over(const so_library *l, sotto_id playlist); // it existed, and was deleted
bool so_library_knows_track(so_library *l, so_str key);
// The track with this key, when its file was another one before: another length or codec, or a clearly different bit
// rate. 0: no, also when only the tags differ.
u32 so_library_replaced(so_library *l, const so_track_in *t);

// ---- For the other modules ----
const char *so_library_key(so_library *l, u32 kind, sotto_id id);           // of a track, album, artist, playlist; "" when there is none
typedef struct so_cover_from { const char *key; /* as so_track_in.cover, "in" replaced by the path of the track */ bool inside; u64 stamp;
    /* changes with the picture; the key of the cache */ } so_cover_from;
bool so_library_cover(so_library *l, sotto_id cover, so_cover_from *out);
// The covers that were shown before and have another picture now, or none, because of imports since the last call
// (opening does not count). Writes at most room ids and returns how many. UINT32_MAX: there are more than room, or no
// memory to remember them; then all count as changed.
u32 so_library_covers_changed(so_library *l, sotto_id *out, u32 room);
const char *so_library_lyrics(so_library *l, sotto_id track, bool *elsewhere); // NULL: none known
void so_library_set_lyrics(so_library *l, sotto_id track, so_str text);
typedef struct so_gain { float track_gain, track_peak, album_gain, album_peak; } so_gain;
so_gain so_library_gain(so_library *l, sotto_id track);
void so_library_set_gain(so_library *l, sotto_id track, float gain, float peak);  // our own measurement
// The length that the engine found, for files that only allow a guess. It is kept as long as the file gives the same
// length as before.
void so_library_set_length(so_library *l, sotto_id track, u32 ms);
void so_library_set_here(so_library *l, sotto_id track, bool here);
// Small values: settings of the app and of other modules.
const char *so_library_note(so_library *l, const char *key);
void so_library_set_note(so_library *l, const char *key, const char *value);
#endif
