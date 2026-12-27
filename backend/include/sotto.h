// Sotto: everything a music app needs except drawing. One C interface for desktop, phones and the web.
//
//   library    your music, from folders or from a server: lists, search, home page, playlists, likes
//   player     queue, gapless playback, outputs, equaliser, volume
//   pictures   covers at the size you draw them, and the colours of a page
//
// These rules hold for every function, unless its comment says otherwise.
//
// Calls and threads
// - Every function may be called from any thread and returns at once. Slow work is done in the background and ends with
//   an event (see sotto_next_event). Only sotto_open, sotto_close and sotto_rest wait for the disk.
// - Lists and rows come from memory within microseconds, so you can ask for them while you draw.
// - A pointer to where an answer is written must not be NULL. A text that is NULL counts as "".
//
// Memory
// - Text is UTF-8. The library copies every text you pass in.
// - Texts and arrays that you get stay valid until sotto_close, or until you read SOTTO_EVENT_SOURCE.
// - What has a sotto_free_ function (lists, results, queues, pictures) is yours until you free it, which you may also do
//   after sotto_close.
//
// Values
// - An id is never 0 and never given to anything else. It survives a restart, a new scan and a moved file.
// - Times are in milliseconds. Dates are in seconds since 1970.
//
// Your files and your language
// - Music files are only read, never changed.
// - The library has no texts for the user. It gives codes, and the app chooses the words. sotto_problem_text is for logs.
#ifndef SOTTO_H
#define SOTTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(SOTTO_SHARED)
#define SOTTO_API __declspec(dllexport)
#elif defined(__GNUC__) && !defined(_WIN32)
#define SOTTO_API __attribute__((visibility("default")))
#else
#define SOTTO_API
#endif

// The number of the structs, values and functions below, made by tools/gen_layout.py. An app and a library that were built
// with different numbers would read wrong memory, so sotto_open refuses that.
#define SOTTO_LAYOUT 2819422134u
SOTTO_API uint32_t sotto_layout(void); // the number of the library

typedef struct sotto sotto;
typedef uint32_t sotto_id;

// A function that returns int32_t gives SOTTO_OK or one of these, unless its comment says otherwise.
typedef enum sotto_problem {
    SOTTO_OK = 0,
    SOTTO_BAD_ARGUMENT = -1,
    SOTTO_NO_MEMORY = -2,
    SOTTO_NO_SPACE = -3,        // the disk is full; changes are kept in memory only
    SOTTO_NOT_FOUND = -4,       // a file or an id that does not exist (any more)
    SOTTO_NOT_ALLOWED = -5,     // the system refuses access to a file or folder
    SOTTO_BAD_FILE = -6,        // damaged, or in an unknown format
    SOTTO_NO_CONNECTION = -7,
    SOTTO_SIGN_IN = -8,         // the server refuses the name, the password or the token
    SOTTO_SERVER = -9,          // the server gave an answer that makes no sense
    SOTTO_NO_OUTPUT = -10,      // there is no output, or another program holds it. No other output is used instead
    SOTTO_IN_USE = -11,         // another copy of the app has this data folder open
    SOTTO_NOT_SUPPORTED = -12,
    SOTTO_NOT_TRUSTED = -13     // this system does not trust the certificate of the server
} sotto_problem;
SOTTO_API const char *sotto_problem_text(int32_t problem);

typedef enum sotto_kind {
    SOTTO_NOTHING = 0,
    SOTTO_TRACK, SOTTO_ALBUM, SOTTO_ARTIST, SOTTO_PLAYLIST,
    SOTTO_GENRE,        // a family of genres, such as rock or jazz
    SOTTO_DECADE,       // its id is its first year, such as 1990; 1 stands for everything before 1970
    SOTTO_EVERYTHING,   // the whole library; the id is ignored
    SOTTO_MIXED         // a list that holds several kinds
} sotto_kind;
#define SOTTO_LIKED 1u  // the id of the playlist of liked tracks. It always exists and cannot be renamed or deleted

// ---------------------------------------------------------------------------------------------------------------
// The host: what the platform does for the library. Every function is optional; its comment says what NULL means.

typedef struct sotto_request {
    uint64_t id;
    const char *method;           // "GET", "POST" ...
    const char *url;
    const char *const *headers;   // name, value, name, value ..., NULL
    const void *body;
    size_t body_size;
    int32_t background;           // 1: a download that nobody is waiting for
} sotto_request;

// Access to files that have no path the C library can open (Android documents, a browser). Called from worker threads.
// path is always the full path: folder + "/" + name. It must end in the real name of the file, because covers and lyrics
// are found by their names.
typedef void (*sotto_file_add)(void *to, const char *path, int32_t is_folder, uint64_t size, int64_t modified);
typedef struct sotto_files {
    // Calls add(to, ...) for everything in the folder. Returns SOTTO_OK or a problem. SOTTO_NOT_FOUND: the folder was
    // deleted, and its tracks go. 1: it is on a memory card or a disk that is out, so they stay, and the scan reports
    // SOTTO_NOT_FOUND.
    int32_t (*list)(void *user, const char *folder, sotto_file_add add, void *to);
    void *(*open)(void *user, const char *path, uint64_t *size); // NULL: the file cannot be opened
    // Only one thread at a time reads the same file.
    int64_t (*read)(void *user, void *file, uint64_t offset, void *buffer, size_t size);
    void (*close)(void *user, void *file);
} sotto_files;

typedef struct sotto_host {
    void *user;                   // passed to every function below

    // Something happened: soon, on any thread you like, call sotto_next_event until it returns 0. Only then is wake
    // called again. wake is called from any thread, must return at once and must not call the library.
    // NULL: call sotto_next_event whenever you want.
    void (*wake)(void *user);

    // Starts a request. Give the answer back with sotto_http_head, sotto_http_body and sotto_http_done, from any thread.
    // The request stays valid until sotto_http_done or http_cancel.
    // - Do not follow redirects: give back the 30x answer with its Location. The library follows it, and leaves out the
    //   token when it leads to another server. (A browser hides redirects, so there let fetch follow them.)
    // - Set no time limit for the whole answer.
    // - If you ask the server for compressed data, decompress it. If the request has an Accept-Encoding header, send that
    //   header unchanged.
    // - http may be called while sotto_open is still running, when you have no sotto to answer to. Keep such answers
    //   until sotto_open has returned.
    // NULL: libcurl on Linux and macOS, WinHTTP on Windows; elsewhere there are no servers.
    void (*http)(void *user, const sotto_request *request);
    // Stops a request. You need not give back anything more for it; whatever still comes is ignored.
    void (*http_cancel)(void *user, uint64_t id);
    // Only for manual mode in a place that may wait, such as a browser worker. Does the whole request, puts the body in
    // buffer and returns its size in bytes, or a problem. If the request has a Range header and the status is not 206,
    // return SOTTO_SERVER. It is used when a track is played before enough of it has loaded.
    // NULL: a track from a server only starts once it has loaded completely.
    int64_t (*http_now)(void *user, const sotto_request *request, void *buffer, size_t size);

    const sotto_files *files;     // NULL: the file system

    // A safe place for tokens, such as a keychain. secret_get copies at most size bytes and returns the length, or -1
    // if there is no such key. secret_set with the value NULL deletes the key.
    // NULL: a file that only its owner can read.
    int32_t (*secret_get)(void *user, const char *key, char *value, size_t size);
    void (*secret_set)(void *user, const char *key, const char *value);
} sotto_host;

typedef struct sotto_config {
    uint32_t layout;             // SOTTO_LAYOUT
    const char *data_folder;     // for what must not be lost: likes, playlists, history, the library
    // For what may be deleted at any time: pictures and streamed music. Nothing else may use this folder.
    // NULL: a folder inside data_folder.
    const char *cache_folder;
    const char *device_name;     // shown by servers, such as "Pixel 8"
    const sotto_host *host;      // copied
    int32_t manual;              // 1: no threads, and you call sotto_pump often (for the web)
    int32_t threads;             // for scans and pictures; 0: chosen for this processor
    int32_t silent;              // 1: never opens a sound card, but time passes as if music played (for tests)
    uint64_t cache_bytes;        // the most that cache_folder may hold, without downloads; 0: 1 GB
    // How much memory covers may take that are kept in case you ask for them again; 0: 64 MB, on phones 24 MB. What was
    // asked for just now stays a moment longer. An app that keeps the covers it draws needs far less: docs/measurements.md.
    uint64_t picture_memory;
} sotto_config;

// Fails with
// - SOTTO_BAD_ARGUMENT if there is no data folder, or if the app was built with another sotto.h (see SOTTO_LAYOUT)
// - SOTTO_IN_USE or SOTTO_NO_MEMORY
// - SOTTO_NOT_SUPPORTED if a newer version of the library wrote this data; nothing was changed
// - SOTTO_NOT_ALLOWED, SOTTO_NOT_FOUND or SOTTO_BAD_FILE if the data folder cannot be created.
// Damaged data is not a failure: everything that can still be read is kept. A full disk is not one either: changes stay
// in memory until there is space again, and SOTTO_EVENT_PROBLEM reports SOTTO_NO_SPACE.
SOTTO_API int32_t sotto_open(const sotto_config *config, sotto **out);
// Saves and closes. No other call may be running. If music plays, it first fades out, which takes about 0.15 s, or up to
// 0.8 s after sotto_rest. So hide the window before you call this.
SOTTO_API void sotto_close(sotto *s);
// Saves now and frees memory that can be filled again later. Call it when the app goes to the background.
SOTTO_API void sotto_rest(sotto *s);
// Tells the library whether it may measure how loud tracks are, for same_volume in sotto_sound. Call it with 1 while the
// device is charging or idle, and with 0 when that ends. Only local files that do not state their loudness are measured,
// once each, including those that a later scan finds. It uses at most a third of one processor core, and
// nothing while same_volume is off. Does nothing in manual mode, where reading a whole track would block
// everything else.
SOTTO_API void sotto_measure(sotto *s, int32_t allowed);
// Manual mode: works for at most about budget milliseconds. Returns the number of milliseconds after which it wants to
// be called again. -1: only after you have called another function or given back an answer.
SOTTO_API int32_t sotto_pump(sotto *s, int32_t budget);

// The answer to a request of sotto_host.http: the head once, the body in any number of pieces, then done.
// headers: as in sotto_request. bytes: copied. problem: SOTTO_OK, SOTTO_NO_CONNECTION or SOTTO_NOT_TRUSTED.
SOTTO_API void sotto_http_head(sotto *s, uint64_t id, int32_t status, const char *const *headers);
SOTTO_API void sotto_http_body(sotto *s, uint64_t id, const void *bytes, size_t size);
SOTTO_API void sotto_http_done(sotto *s, uint64_t id, int32_t problem);

// ---------------------------------------------------------------------------------------------------------------
// Events: what has changed since you last asked

typedef enum sotto_event_type {
    SOTTO_EVENT_NONE = 0,
    // The source is another one, or there is none now, or it was read again after memory ran out. Forget every id and
    // every text, and ask for everything again.
    SOTTO_EVENT_SOURCE,
    SOTTO_EVENT_SIGN_IN,     // see sotto_get_sign_in
    SOTTO_EVENT_LIBRARY,     // lists may have changed: ask again for those on screen
    SOTTO_EVENT_SCAN,        // see sotto_get_scan; comes at most a few times a second
    SOTTO_EVENT_TRACK,       // another track is playing (id), or none (0)
    SOTTO_EVENT_PLAYER,      // sotto_get_player has changed: playing, position after a seek, volume, repeat ...
    SOTTO_EVENT_QUEUE,
    SOTTO_EVENT_OUTPUTS,     // an output came or went, or another one is in use
    SOTTO_EVENT_LIKES,       // something was liked or unliked (kind and id)
    SOTTO_EVENT_PLAYLISTS,   // a playlist has changed (id), or the list of playlists (0)
    SOTTO_EVENT_HOME,        // the pins, the recent list or a section of the home page
    SOTTO_EVENT_PICTURE,     // a picture that you asked for is ready (id: the cover)
    SOTTO_EVENT_LYRICS,      // the lyrics of a track are ready (id)
    SOTTO_EVENT_DOWNLOADS,   // see sotto_get_download (kind and id). SOTTO_EVERYTHING: all of them, as they wait now, or go on
    // Something failed: problem says what went wrong, kind and id say with what. If it was a track, playback has gone on
    // with the next one. With kind SOTTO_NOTHING, saving or opening a source failed, and no track was skipped.
    SOTTO_EVENT_PROBLEM,
    // The picture of a cover (id) has changed, or that of all covers (0). Discard your copies of it and its look.
    SOTTO_EVENT_COVERS
} sotto_event_type;
typedef struct sotto_event {
    int32_t type, problem;
    uint32_t kind;
    sotto_id id;
} sotto_event;
// Gives the oldest unread event and returns 1, or returns 0 if there is none.
// There are never many unread events: equal ones become one, and too many of one type become a single one with id 0.
// Where an event normally has an id, 0 therefore means several things: ask again for everything on screen.
SOTTO_API int32_t sotto_next_event(sotto *s, sotto_event *out);

// ---------------------------------------------------------------------------------------------------------------
// The source: where the music comes from. There is one at a time. Likes, playlists, pins and history belong to a source
// and are there again when you come back to it.
// Changing the source takes a moment. SOTTO_EVENT_SOURCE tells when it is done.

typedef enum sotto_source_type {
    SOTTO_SOURCE_NONE = 0, SOTTO_SOURCE_LOCAL, SOTTO_SOURCE_NAVIDROME /* and all other Subsonic servers */, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX,
    // All of Tidal, through a hifi-api server. The library has only what was found by sotto_search so far, and the albums
    // and artists that were opened. More arrives a moment after a search or after opening one: SOTTO_EVENT_LIBRARY.
    // Likes, playlists and history stay on this device, so sotto_sign_out deletes them.
    SOTTO_SOURCE_HIFI
} sotto_source_type;
typedef struct sotto_source {
    uint32_t type;
    const char *name;         // of the server; "" for local files
    const char *address;      // "" for local files
    const char *user;
    int32_t can_download;     // show Download
    int32_t can_choose_quality;
    int32_t saves_albums;     // albums can be liked: show the heart on them, and the Albums page lists only liked ones. Always 0 in this version
    int32_t connected;        // 0: the server has not answered for some seconds. Sotto keeps looking for it. SOTTO_EVENT_SCAN tells of changes
} sotto_source;
SOTTO_API void sotto_get_source(sotto *s, sotto_source *out);
// These two choose a source. SOTTO_SIGN_IN: nobody has signed in to such a server yet, so call sotto_sign_in instead.
SOTTO_API int32_t sotto_use_files(sotto *s);     // SOTTO_SOURCE_LOCAL
SOTTO_API int32_t sotto_use_server(sotto *s, uint32_t type);
// Tells about a source without using it. Returns 1 and who is signed in where, or 0 if sotto_sign_in is needed first.
// Always 1 for local files.
SOTTO_API int32_t sotto_get_known(sotto *s, uint32_t type, sotto_source *out);

// The folders of local files. Adding or removing one starts a scan.
// - The tracks of a removed folder disappear when that scan has ended.
// - A folder that cannot be reached, for example on a disk that is not plugged in, keeps its tracks.
// - While a server is the source, a new folder waits: it is read after sotto_use_files.
SOTTO_API uint32_t sotto_folder_count(sotto *s);
SOTTO_API const char *sotto_folder(sotto *s, uint32_t index);
SOTTO_API int32_t sotto_add_folder(sotto *s, const char *path);
SOTTO_API int32_t sotto_remove_folder(sotto *s, const char *path);
// Looks for changes in the source. Only files whose size or date has changed are read again, or all of them if thorough
// is 1. SOTTO_NOT_FOUND: there is no source.
// Nothing looks for changes by itself, so call this after sotto_open and whenever the app comes to the front.
SOTTO_API int32_t sotto_scan(sotto *s, int32_t thorough);

typedef struct sotto_scan_state {
    int32_t running;
    uint32_t done, total;     // total grows while folders are still being listed
    uint32_t added, changed, removed, unreadable;
    int32_t problem;          // of the last scan: SOTTO_OK, SOTTO_NO_CONNECTION, SOTTO_NOT_FOUND (a folder is missing) ...
} sotto_scan_state;
SOTTO_API void sotto_get_scan(sotto *s, sotto_scan_state *out);

// Signs in to a server and, when that works, makes it the source. SOTTO_EVENT_SIGN_IN and sotto_get_sign_in tell how it
// goes.
// - Navidrome and Jellyfin: address, user and password. The password is not kept.
// - Plex, and Jellyfin without a password: the user opens a link or types a code elsewhere (see sotto_sign_in_state).
// - hifi-api: address, and the key of the server as the password, or "" if it needs none. user is not used.
// An address without a scheme is tried with https first. An address that contains a password
// ("https://user:password@...") is refused.
SOTTO_API int32_t sotto_sign_in(sotto *s, uint32_t type, const char *address, const char *user, const char *password);
SOTTO_API void sotto_cancel_sign_in(sotto *s);
// Forgets the token and deletes everything that this library keeps for servers of this type, for every user who has
// signed in to one: lists, downloads, covers, and changes that have not reached the server yet. So ask the user first.
// Nothing is deleted on the server, and the user's own files are never touched.
// To change to another user, call sotto_sign_in without signing out: what belongs to the first user then stays for when
// they come back.
SOTTO_API void sotto_sign_out(sotto *s, uint32_t type);
typedef struct sotto_sign_in_state {
    uint32_t type;
    int32_t running;
    int32_t problem;
    const char *code, *link;  // for the user to type or open; "" when not needed
} sotto_sign_in_state;
SOTTO_API void sotto_get_sign_in(sotto *s, sotto_sign_in_state *out);

// ---------------------------------------------------------------------------------------------------------------
// Library: lists

// A list never changes. Free it with sotto_free_list.
typedef struct sotto_list {
    uint32_t kind;            // of every entry, or SOTTO_MIXED: see kinds
    uint32_t count;
    const sotto_id *ids;
    const uint8_t *kinds;     // the kind of each entry if kind is SOTTO_MIXED, otherwise NULL
} sotto_list;
SOTTO_API void sotto_free_list(sotto_list *list);

typedef enum sotto_sort {
    // The natural order. Tracks of an album or playlist: their own order. Albums of an artist: newest first.
    // Everything else: as SOTTO_SORT_ADDED.
    SOTTO_SORT_OWN = 0,
    // Newest first. Tracks of one album stay together, at the date of the oldest of them. Tracks without an album stand
    // between the albums.
    SOTTO_SORT_ADDED,
    SOTTO_SORT_NAME,
    SOTTO_SORT_ARTIST,
    SOTTO_SORT_YEAR,          // newest first
    SOTTO_SORT_COUNT          // artists: most albums first
} sotto_sort;
// HERE: on this device. HIRES: more than 16 bits and more than 48 kHz, or DSD. ALONE: tracks without an album, for the
// page of an artist, where the albums do not show them; of artists, those with such tracks; no albums.
typedef enum sotto_filter { SOTTO_FILTER_NONE = 0, SOTTO_FILTER_HERE, SOTTO_FILTER_HIRES, SOTTO_FILTER_ALONE } sotto_filter;
// Lists all things of one kind (what: tracks, albums, artists, playlists, genres or decades) that belong to something
// (of and id). find: words that must occur in them, or "". For example:
//   sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, "")   the Albums page
//   sotto_get_list(s, SOTTO_TRACK, SOTTO_ALBUM, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "")          an album page
// An unknown id gives an empty list. This and all other functions that return a list return NULL only when out of memory.
SOTTO_API sotto_list *sotto_get_list(sotto *s, uint32_t what, uint32_t of, sotto_id id, uint32_t sort, uint32_t filter, const char *find);
// The most played tracks of an artist, or of the whole library if artist is 0. Liked tracks come first among those that
// were played equally often. Tracks that were neither played nor liked fill the rest.
SOTTO_API sotto_list *sotto_most_played(sotto *s, sotto_id artist, uint32_t limit);
SOTTO_API sotto_list *sotto_similar(sotto *s, uint32_t kind, sotto_id id, uint32_t limit); // albums like an album, or artists like an artist

// How long these tracks are together, in ms. For example what is still to come:
//   sotto_length_of(s, queue->tracks + queue->current + 1, queue->count - queue->current - 1)
SOTTO_API uint64_t sotto_length_of(sotto *s, const sotto_id *tracks, uint32_t count);

// Where each letter or year begins in a list, for a fast scroll bar.
// value depends on how the list was sorted:
//   NAME, ARTIST   the first letter as a capital, a Unicode character. '#': a digit or a sign. "The" and the like are
//                  skipped, and the accents are gone, as in the order of the list
//   YEAR, ADDED    the year
//   COUNT          the number of albums
// 0: none of these, for example an unknown year, or a Chinese name, as there are thousands of first characters.
typedef struct sotto_mark { uint32_t index, value; } sotto_mark;
// kind, ids, count, sort: the list, and the sort that you asked for; SOTTO_SORT_OWN has no marks. Returns how many of the
// most places in out were filled.
SOTTO_API uint32_t sotto_get_marks(sotto *s, uint32_t kind, const sotto_id *ids, uint32_t count, uint32_t sort, sotto_mark *out, uint32_t most);

// ---------------------------------------------------------------------------------------------------------------
// Library: rows, the details of what is in a list

typedef enum sotto_codec {
    SOTTO_CODEC_UNKNOWN = 0, SOTTO_CODEC_PCM, SOTTO_CODEC_FLAC, SOTTO_CODEC_ALAC, SOTTO_CODEC_WAVPACK, SOTTO_CODEC_APE, SOTTO_CODEC_DSD,
    SOTTO_CODEC_MP3, SOTTO_CODEC_AAC, SOTTO_CODEC_VORBIS, SOTTO_CODEC_OPUS, SOTTO_CODEC_WMA, SOTTO_CODEC_OTHER
} sotto_codec;
SOTTO_API const char *sotto_codec_name(uint32_t codec); // such as "FLAC"
typedef struct sotto_format {
    uint32_t codec;
    uint32_t rate;            // Hz; for DSD the rate of its single bits, such as 2822400
    uint32_t bits;            // 0 for lossy formats
    uint32_t channels;
    uint32_t kbps;            // on average; 0: not known
    int32_t lossless;
} sotto_format;

typedef struct sotto_track {
    sotto_id id, album, artist, cover;   // cover 0: none
    const char *title;                   // never empty: the file name if the track has no title
    const char *artist_name;             // as written on the track, such as "A feat. B"
    const char *album_title;             // "" if the track belongs to no album
    uint32_t length;                     // ms
    uint32_t disc, number;               // 0: not known
    uint32_t year;
    uint32_t plays;
    int32_t liked;
    int32_t here;                        // on this device
    int32_t gone;                        // the file is missing; the track stays because it is liked, in a playlist or in the queue
    sotto_format format;
} sotto_track;
typedef struct sotto_album {
    sotto_id id, artist, cover;
    const char *title, *artist_name;     // artist 0 and "": by several artists, or no artist is known, see several_artists
    const char *genre;                   // the first one, as written in the files, or ""
    const char *label;
    uint32_t year, tracks, discs;
    int32_t several_artists;             // 1: the app writes "Various artists". 0 and artist 0: "Unknown artist"
    uint64_t length;
    int64_t added;
    int32_t liked, here;
    sotto_format format;                 // that of most of its tracks
} sotto_album;
typedef struct sotto_artist {
    sotto_id id, cover;                  // the cover of an album if there is no picture of the artist
    const char *name;
    const char *genres;                  // such as "Slowcore, Americana"
    uint32_t albums, tracks;
} sotto_artist;
typedef struct sotto_playlist {
    sotto_id id;
    const char *title;                   // "" for liked tracks: the app names them
    uint32_t tracks;
    uint64_t length;
    uint32_t covers;                     // how many of the next array are set
    sotto_id cover[6];                   // the first different ones, in the order of the tracks
    int32_t can_edit;
} sotto_playlist;
typedef struct sotto_tile {              // a genre or a decade
    uint32_t kind;
    sotto_id id;                         // a genre has the same id in every library, so the app can translate its name
    const char *name;                    // English, such as "1990s"; "" for before 1970
    uint32_t albums;
    sotto_id cover;
} sotto_tile;
// These fill one row for each of count ids and return how many were found. An unknown id gives a row with id 0.
SOTTO_API uint32_t sotto_get_tracks(sotto *s, const sotto_id *ids, uint32_t count, sotto_track *out);
SOTTO_API uint32_t sotto_get_albums(sotto *s, const sotto_id *ids, uint32_t count, sotto_album *out);
SOTTO_API uint32_t sotto_get_artists(sotto *s, const sotto_id *ids, uint32_t count, sotto_artist *out);
SOTTO_API uint32_t sotto_get_playlists(sotto *s, const sotto_id *ids, uint32_t count, sotto_playlist *out);
SOTTO_API uint32_t sotto_get_tiles(sotto *s, uint32_t kind, const sotto_id *ids, uint32_t count, sotto_tile *out);
// A short row for a thing of any kind, for lists that mix them: pins, recent, recent searches, the best match.
typedef struct sotto_row {
    uint32_t kind;                       // SOTTO_NOTHING: it does not exist any more
    sotto_id id, cover;
    uint32_t count;                      // albums of an artist, genre or decade; tracks of an album or playlist; 0 for a track
    int32_t several_artists;             // of an album, as in sotto_album
    const char *title;                   // "" for liked tracks and for before 1970: the app names them
    const char *subtitle;                // the artist of a track or an album, otherwise ""
    int64_t played;                      // when it was last played from, for what is in sotto_recent; 0: not known
} sotto_row;
SOTTO_API uint32_t sotto_get_rows(sotto *s, const uint8_t *kinds, const sotto_id *ids, uint32_t count, sotto_row *out);
// The path of a track, to show the user where the file is; "" for a server. These are the bytes of the file system,
// which on Linux may not be valid UTF-8.
SOTTO_API const char *sotto_track_path(sotto *s, sotto_id track);

// ---------------------------------------------------------------------------------------------------------------
// Search. Accents, case and punctuation do not matter, words may be incomplete, and small typing errors are forgiven
// when nothing fits better.

typedef struct sotto_results {
    uint32_t best_kind;       // SOTTO_NOTHING if no result is clearly the best
    sotto_id best;
    sotto_list tracks, albums, artists, playlists; // best first
    const uint32_t *matches;  // for each of playlists, how many of tracks it holds; 0: it is here for its title
    sotto_list lyrics;        // tracks where only the lyrics contain the words
    // For each of lyrics: the index of the line, the line, and when it begins, in ms (UINT32_MAX: not known).
    const uint32_t *lines;
    const char *const *texts;
    const uint32_t *times;
} sotto_results;
// limit: the most results of each kind; 0: 50. Right after a large library was opened, results may still be missing.
// Search again at SOTTO_EVENT_LIBRARY, as you do for lists.
SOTTO_API sotto_results *sotto_search(sotto *s, const char *text, uint32_t limit);
SOTTO_API void sotto_free_results(sotto_results *results);
// Finds the parts of text that a search for query matches, to make them bold. pairs gets a start and a length in bytes
// for each part, and has room for most of these pairs. Returns the number of pairs.
SOTTO_API uint32_t sotto_highlight(const char *text, const char *query, uint32_t *pairs, uint32_t most);
SOTTO_API void sotto_remember_search(sotto *s, uint32_t kind, sotto_id id); // call it when the user opens a result
SOTTO_API sotto_list *sotto_recent_searches(sotto *s);
SOTTO_API uint32_t sotto_forget_search(sotto *s, uint32_t kind, sotto_id id); // kind SOTTO_NOTHING: all. Returns a number for sotto_undo

// ---------------------------------------------------------------------------------------------------------------
// Changes by the user
//
// Functions that change something and return uint32_t give a number for sotto_undo, or 0 if nothing was changed. This also
// holds for sotto_forget_search, sotto_download and the functions that change the queue. The last 32 changes can be
// undone, until the source changes.

SOTTO_API int32_t sotto_undo(sotto *s, uint32_t change); // SOTTO_NOT_FOUND: this change can no longer be undone
SOTTO_API uint32_t sotto_like(sotto *s, uint32_t kind, sotto_id id, int32_t liked); // a track, or an album if sotto_source.saves_albums is 1
// Returns the id of the playlist, or 0 if it was not made, for example because there is no source. That is also so at the
// start, before the first SOTTO_EVENT_SOURCE.
SOTTO_API sotto_id sotto_new_playlist(sotto *s, const char *title);
SOTTO_API uint32_t sotto_rename_playlist(sotto *s, sotto_id playlist, const char *title);
SOTTO_API uint32_t sotto_delete_playlist(sotto *s, sotto_id playlist);
SOTTO_API uint32_t sotto_playlist_add(sotto *s, sotto_id playlist, uint32_t kind, sotto_id id); // a track, or all tracks of anything else
SOTTO_API uint32_t sotto_playlist_remove(sotto *s, sotto_id playlist, uint32_t index, uint32_t count); // SOTTO_LIKED: only with count 1
SOTTO_API uint32_t sotto_playlist_move(sotto *s, sotto_id playlist, uint32_t from, uint32_t to); // to: its index afterwards

// Pins: what the user keeps at the top of the home page.
#define SOTTO_MOST_PINS 9
SOTTO_API sotto_list *sotto_pins(sotto *s);
SOTTO_API uint32_t sotto_pin(sotto *s, uint32_t kind, sotto_id id, int32_t pinned); // also 0 if there are SOTTO_MOST_PINS already
SOTTO_API uint32_t sotto_move_pin(sotto *s, uint32_t from, uint32_t to);
SOTTO_API sotto_list *sotto_recent(sotto *s, uint32_t limit);  // albums, playlists and artists that were played from, latest first

// The sections of the home page:
//   ADDED       albums that were added last
//   PLAYLISTS   playlists, those played last first
//   UNPLAYED    albums that were never played, chosen by what the user listens to; empty until something was played
//   FORGOTTEN   albums that were played often, but not for some time
//   ARTISTS     artists with the most albums, only until something has been played
typedef enum sotto_section {
    SOTTO_HOME_ADDED = 0, SOTTO_HOME_PLAYLISTS, SOTTO_HOME_UNPLAYED, SOTTO_HOME_FORGOTTEN, SOTTO_HOME_ARTISTS, SOTTO_HOME_SECTIONS
} sotto_section;
// What a section holds, without what is pinned or playing. Do not show a section that is empty.
// A suggestion for the first day, when nothing is pinned and nothing was played: "Shuffle all" and albums as tiles
// (sotto_get_list), then SOTTO_HOME_ARTISTS on a desktop or SOTTO_HOME_PLAYLISTS on a phone.
SOTTO_API sotto_list *sotto_home(sotto *s, uint32_t section, uint32_t limit);
// The order of the first four sections, and whether each of them is shown.
SOTTO_API void sotto_get_home_order(sotto *s, uint8_t section[4], uint8_t shown[4]);
SOTTO_API void sotto_set_home_order(sotto *s, const uint8_t section[4], const uint8_t shown[4]);

// keep 1: downloads all tracks of something, and returns 0. keep 0: removes them from this device. That can be undone for
// ten minutes, without a connection too, as the files stay until then, or until the app is closed or the disk is full.
SOTTO_API uint32_t sotto_download(sotto *s, uint32_t kind, sotto_id id, int32_t keep);
typedef struct sotto_download_state {
    uint32_t tracks, done;
    uint64_t bytes, bytes_done;
    int32_t running, problem;
    int32_t waiting;         // 1: it is running, but waits for a connection that is not metered (see sotto_set_metered)
} sotto_download_state;
SOTTO_API void sotto_get_download(sotto *s, uint32_t kind, sotto_id id, sotto_download_state *out); // SOTTO_EVERYTHING: all that are running

// Notes: small values that the app wants to keep, such as "theme". A text that you got stays valid until sotto_close, so
// every new value uses memory until then. Do not use notes for something that changes every second.
SOTTO_API const char *sotto_get_note(sotto *s, const char *key); // "" if there is none
SOTTO_API void sotto_set_note(sotto *s, const char *key, const char *value);

// ---------------------------------------------------------------------------------------------------------------
// Player

#define SOTTO_ANY UINT32_MAX
// Replaces the queue with all tracks of something and plays it, beginning with the track at index start. With shuffle, that
// track comes first and the others are mixed; SOTTO_ANY: any track may come first.
// SOTTO_NOT_FOUND: there is nothing to play.
SOTTO_API int32_t sotto_play(sotto *s, uint32_t kind, sotto_id id, uint32_t start, int32_t shuffle);
// The same with a list of tracks, as they stand on a page. from and from_id: what the page shows, for sotto_recent;
// SOTTO_NOTHING for search results.
SOTTO_API int32_t sotto_play_tracks(sotto *s, const sotto_id *tracks, uint32_t count, uint32_t start, int32_t shuffle, uint32_t from, sotto_id from_id);
// These two add to the queue: after the current track, or at the end. They return a number for sotto_undo.
SOTTO_API uint32_t sotto_play_next(sotto *s, uint32_t kind, sotto_id id);
SOTTO_API uint32_t sotto_play_last(sotto *s, uint32_t kind, sotto_id id);
SOTTO_API void sotto_set_playing(sotto *s, int32_t playing);
SOTTO_API void sotto_next(sotto *s);
SOTTO_API void sotto_previous(sotto *s);              // after the first 4 seconds of a track: back to its start
SOTTO_API void sotto_seek(sotto *s, uint32_t position);
typedef enum sotto_repeat { SOTTO_REPEAT_OFF = 0, SOTTO_REPEAT_ALL, SOTTO_REPEAT_ONE } sotto_repeat;
SOTTO_API void sotto_set_repeat(sotto *s, uint32_t repeat);
SOTTO_API void sotto_set_shuffle(sotto *s, int32_t shuffle); // 1: mixes the tracks still to come. 0: puts them back in their order

typedef struct sotto_player {
    int32_t playing;          // what the play button shows
    int32_t waiting;          // for data from a server
    sotto_id track;           // 0: none
    uint32_t entry;           // its number in the queue
    uint32_t length;
    // In ms, at the moment `at`. You need not ask again to move the progress bar: while playing and not waiting, the
    // track is now at position + (sotto_now() - at).
    double position;
    double at;                // on the clock of sotto_now
    float volume;             // of the output in use: 0 to 1, as a slider shows it
    int32_t muted;
    uint32_t repeat;
    int32_t shuffle;
    int32_t can_next, can_previous;
    uint32_t from_kind;       // what the music was started from
    sotto_id from;
} sotto_player;
SOTTO_API void sotto_get_player(sotto *s, sotto_player *out);
SOTTO_API double sotto_now(void);

// The queue in the order of playing, beginning with the tracks already played. A track can be in it twice, so every entry
// has its own number.
// Right after more than 512 tracks were shuffled, the list may end early, at least 64 tracks after the current one. The
// order of what is there is final. SOTTO_EVENT_QUEUE comes once the queue is complete, a few milliseconds later. A change
// to the queue in that time waits until it is complete.
typedef struct sotto_queue {
    uint32_t count, current;  // current: the index of the current track, or count if there is none
    const sotto_id *tracks;
    const uint32_t *entries;
} sotto_queue;
SOTTO_API sotto_queue *sotto_get_queue(sotto *s);
SOTTO_API void sotto_free_queue(sotto_queue *queue);
SOTTO_API void sotto_queue_go(sotto *s, uint32_t entry);
SOTTO_API uint32_t sotto_queue_remove(sotto *s, uint32_t entry);
SOTTO_API uint32_t sotto_queue_move(sotto *s, uint32_t entry, uint32_t before); // before: another entry, or 0 for the end
SOTTO_API uint32_t sotto_queue_clear(sotto *s);                                  // removes what is still to come

// ---------------------------------------------------------------------------------------------------------------
// Sound

// OTHER: not known, which it always is outside Linux. BUILT_IN: a sound card in the computer. SCREEN: over HDMI or DisplayPort.
typedef enum sotto_output_type { SOTTO_OUTPUT_OTHER = 0, SOTTO_OUTPUT_BUILT_IN, SOTTO_OUTPUT_USB, SOTTO_OUTPUT_BLUETOOTH, SOTTO_OUTPUT_SCREEN } sotto_output_type;
typedef struct sotto_output {
    const char *id;           // "": the output that the system chooses
    const char *name;
    int32_t in_use, present, is_default;
    int32_t can_direct;       // can play the samples of the file unchanged, without the mixer of the system
    uint32_t rate, bits;      // the highest it accepts; 0: not known
    uint32_t type;            // sotto_output_type, for a picture
} sotto_output;
SOTTO_API uint32_t sotto_output_count(sotto *s);
SOTTO_API int32_t sotto_get_output(sotto *s, uint32_t index, sotto_output *out); // index SOTTO_ANY: the one in use
SOTTO_API int32_t sotto_use_output(sotto *s, const char *id);

// Volume, mute and equaliser are kept for each output separately.
SOTTO_API void sotto_set_volume(sotto *s, float volume);
SOTTO_API void sotto_set_muted(sotto *s, int32_t muted);
#define SOTTO_EQ_BANDS 10 // 31 62 125 250 500 1k 2k 4k 8k 16k Hz
SOTTO_API void sotto_get_equaliser(sotto *s, float db[SOTTO_EQ_BANDS]);
SOTTO_API void sotto_set_equaliser(sotto *s, const float db[SOTTO_EQ_BANDS]); // -12 to 12 dB. All 0: off, and the samples stay unchanged

// These settings hold for all outputs.
typedef struct sotto_sound {
    int32_t same_volume;      // plays all tracks equally loud. An album played as a whole keeps its own differences
    // ms, at most 12000; 0: none, tracks follow each other without a gap. There is never a crossfade within an album, or
    // between tracks with different sample rates or numbers of channels.
    uint32_t crossfade;
    uint32_t quality;         // the highest kbps for streaming; 0: the original file
    uint32_t quality_mobile;  // the same for a metered connection
    int32_t direct;           // gives an output with can_direct the samples unchanged. No other program can use it meanwhile
} sotto_sound;
SOTTO_API void sotto_get_sound(sotto *s, sotto_sound *out);
SOTTO_API void sotto_set_sound(sotto *s, const sotto_sound *sound);
SOTTO_API void sotto_set_metered(sotto *s, int32_t metered); // call it when the connection changes. 1: data costs money, and downloads wait

// How DSD files are played. This is kept for each output separately.
//
// SOTTO_DSD_CONVERT makes PCM out of them. SOTTO_DSD_DOP sends them to the converter unchanged, packed as DoP, as long as
// the volume is 1 and nothing else changes the sound. Otherwise they are converted too, and sotto_get_path says why.
// - Only use DoP for a converter that supports it. Others play a quiet noise instead of music. No system can tell whether
//   a converter supports DoP, so ask the user.
// - DoP also needs sotto_sound.direct, which this function does not turn on. A switch in an app should set both.
// - There is no crossfade to or from a DSD track while DoP is on.
typedef enum sotto_dsd { SOTTO_DSD_CONVERT = 0, SOTTO_DSD_DOP = 1 } sotto_dsd;
// output: its id, or "" for the one that the system chooses now. The setting belongs to that device in that port: plugged
// in elsewhere, it is off until you set it again.
// SOTTO_NOT_FOUND: there is no such output now.
// SOTTO_NOT_SUPPORTED: it cannot work, because the output has no can_direct or because the system does not say which
// converter it is. Only Linux does.
SOTTO_API int32_t sotto_set_dsd(sotto *s, const char *output, uint32_t how);
SOTTO_API uint32_t sotto_get_dsd(sotto *s, const char *output); // a sotto_dsd

// What happens to the sound between the file and the output.
enum {
    SOTTO_PATH_LOSSY = 1 << 0,       // the format of the file is lossy
    SOTTO_PATH_CONVERTED = 1 << 1,   // the server sent a smaller copy
    SOTTO_PATH_VOLUME = 1 << 2, SOTTO_PATH_SAME_VOLUME = 1 << 3, SOTTO_PATH_EQUALISER = 1 << 4, SOTTO_PATH_CROSSFADE = 1 << 5,
    SOTTO_PATH_RESAMPLED = 1 << 6, SOTTO_PATH_CHANNELS = 1 << 7, SOTTO_PATH_FEWER_BITS = 1 << 8,
    SOTTO_PATH_MIXER = 1 << 9,       // the sound goes through the mixer of the system
    SOTTO_PATH_DAMAGED = 1 << 10,    // some samples were missing or damaged
    SOTTO_PATH_NOT_KNOWN = 1 << 11,  // the library changed nothing, but cannot tell whether the output does
    SOTTO_PATH_DOP = 1 << 12,        // DSD goes out unchanged, packed as DoP. The only step that is possible when exact is 1
    SOTTO_PATH_FROM_DSD = 1 << 13,   // DSD was converted to PCM: SOTTO_DSD_DOP is off for this output, or the other steps are the reason
    SOTTO_PATH_DSD_REFUSED = 1 << 14 // comes with SOTTO_PATH_FROM_DSD: DoP is on, but this file could not be sent to the output as DoP
};
typedef struct sotto_path {
    sotto_format file;
    uint32_t rate, bits, channels;   // what is sent to the output
    uint32_t steps;                  // SOTTO_PATH_ bits
    int32_t exact;                   // 1: every sample reaches the output as it is in the file. 0: steps says why not, and is never 0
} sotto_path;
SOTTO_API void sotto_get_path(sotto *s, sotto_path *out);

// ---------------------------------------------------------------------------------------------------------------
// Pictures, colours and lyrics
//
// Ask for these while you draw. The functions return
// - SOTTO_READY (1) and what you asked for
// - SOTTO_WAIT (0) if it is not ready yet: an event follows, and then you ask again
// - a problem, which is less than 0. So do not test the result as true or false.
// SOTTO_EVENT_PICTURE tells about covers and looks, SOTTO_EVENT_LYRICS about lyrics.
// What was asked for last is made first, so fast scrolling does not wait for pictures that are already off the screen.

typedef enum sotto_answer { SOTTO_WAIT = 0, SOTTO_READY = 1 } sotto_answer;
// Free it with sotto_free_picture.
typedef struct sotto_picture {
    uint32_t width, height;
    const uint8_t *rgba;      // width * height * 4 bytes, opaque
    void *held;               // for sotto_free_picture
} sotto_picture;
// side: the side of the square that you draw, in physical pixels. The picture is cut to a square from its middle and has
// this size, but at most 2048 pixels and never more than the original.
// You may keep a picture for as long as you like. A cover keeps its id when its picture changes; SOTTO_EVENT_COVERS tells
// you to ask again.
SOTTO_API int32_t sotto_get_cover(sotto *s, sotto_id cover, uint32_t side, sotto_picture *out);
SOTTO_API void sotto_free_picture(sotto_picture *picture);
// The same picture as a JPEG file in cache_folder, for example for a lock screen. out gets its path. The file stays until
// you have asked for 16 others, or until the next start.
SOTTO_API int32_t sotto_cover_file(sotto *s, sotto_id cover, uint32_t side, const char **out);

#define SOTTO_BACKDROP_SIDE 96
// The colours of a page with this cover. docs/colours.md explains how they are chosen.
typedef struct sotto_look {
    // The accent colour as 0xRRGGBB. fill: buttons. line: thin shapes, such as progress bars and icons. text: small text
    // in the accent colour. on_fill: text and icons on fill.
    uint32_t fill, line, text, on_fill;
    // The blurred picture behind the page, as opaque RGBA. Draw it enlarged, with this opacity: text on it stays readable.
    float opacity;
    uint8_t backdrop[SOTTO_BACKDROP_SIDE * SOTTO_BACKDROP_SIDE * 4];
} sotto_look;
// light: 1 for a light theme, 0 for a dark one. cover 0: a neutral look, which is always ready.
SOTTO_API int32_t sotto_get_look(sotto *s, sotto_id cover, int32_t light, sotto_look *out);

typedef struct sotto_lyrics {
    uint32_t count;
    int32_t timed;            // 0: text without times
    const uint32_t *times;    // when each line begins, in ms, rising; NULL if not timed
    const char *const *lines;
} sotto_lyrics;
SOTTO_API int32_t sotto_get_lyrics(sotto *s, sotto_id track, sotto_lyrics *out); // SOTTO_NOT_FOUND: there are none

#ifdef __cplusplus
}
#endif
#endif
