// The inside of the library: how its rows lie in memory. Only for library*.c, lists.c, home.c and their tests.
//
//   track -> part -> album     A part is all tracks whose tags and folder say the same about their album. Which album a
//                              part belongs to is decided only among the parts with the same title (library_albums.c),
//                              so a new track never touches the others.
//   track -> name -> artist    A name is an artist as written; an artist has one or more names.
//
// Rows lie in blocks that are shared with the mapped snapshot and with a snapshot being written. The first change to a
// shared block makes a copy of it. So opening copies nothing, and saving holds the lock only to note where the blocks
// are.
#ifndef SO_LIBRARY_DATA_H
#define SO_LIBRARY_DATA_H
#include "library.h"
#include "search.h"
#include "text.h"

// ---- Memory ----
typedef struct so_piece { u8 *at; u32 size; bool mapped; } so_piece; // on the heap, with the number of its users before it, or in the snapshot
#define SO_ROWS 1024u
typedef struct so_table { so_piece *piece; u32 pieces, room, count, size; } so_table; // size: of a row. Row 0 is all zeros and means "none"
#define SO_SHARDS 64u
typedef struct so_map { so_piece shard[SO_SHARDS]; u32 count[SO_SHARDS]; } so_map;     // hash -> rows, in slots of hash << 32 | row; 0: free
#define SO_RUN 512u
typedef struct so_run { so_piece ids; u32 count; } so_run;
typedef struct so_order { so_run *run; u32 runs, room, count; } so_order;             // ids in order, in runs of at most SO_RUN
typedef struct so_texts { so_piece *chunk; u32 chunks, room, used; } so_texts;        // chunks of 64 KB that are only added to; used: bytes of the last one

// ---- Rows ----
enum { T_LIKED = 1, T_HERE = 2, T_GONE = 4, T_LYRICS_ELSEWHERE = 8, T_COVER_INSIDE = 16, T_MEASURED = 32, T_TIMED = 64 /* the length was measured */ };
typedef struct so_track {    // what a row on the screen needs
    u32 key, title, artist /* as written */, name /* the first artist */;
    u32 part, next /* in the part */, credits /* the other artists */, cover;
    u32 length, added, plays, last;
    u32 genres;
    u16 year, number, kbps, format;
    u16 disc; u8 flags, shown /* its cover has been a cover of something: the screen may keep the picture */;
} so_track;
typedef struct so_more {     // the rest; the same row number
    u32 size, stamp, record /* hash of what came in */, mb, label, start /* of its sort key */, sort_title, lyrics;
    u32 before /* in the part */, name_next, name_before;
    i16 track_gain, album_gain; u16 track_peak, album_peak;
    u32 file_length /* what the file or server says; so_track.length may be a better one */, picture /* as in so_track_in */;
} so_more;
#define DISCS 1024u // disc numbers are below this
enum { P_ARTIST = 1 /* an album artist is given */, P_MANY = 2 /* and it is "Various Artists" */, P_COMPILATION = 4, P_LOOSE = 8 /* no album */,
    P_SERVER = 16 };
typedef struct so_part {
    u32 set, who /* NAMES: the album artist, or the first artist */, artist /* as written */, title, sort_title, mb, key, added;
    u32 album, album_next, set_next, first, last, count /* tracks that are there */;
    u16 year; u8 codec, flags;
    u32 in_row; // 1: its tracks are the rows first, first + 1 and so on in this order, so lists need not follow the chain
} so_part;
typedef struct so_set { u32 folder, family, first, family_next, folder_next, live /* parts with tracks */; } so_set; // one title in one folder
typedef struct so_family { u32 title /* folded */, first, tracks, dirty; } so_family;          // all sets with one title
typedef struct so_folder { u32 path, first, live /* sets with tracks */; } so_folder;           // discs count as the folder they are in
typedef struct so_name { u32 text, key, artist, artist_next, sort, first, credits, count; } so_name;
typedef struct so_credit { u32 track, name, next /* of the track */, name_next, name_before; } so_credit;
enum { A_DIRTY = 1, A_LISTED = 2, A_NAMED = 4 /* genres are right */ };
typedef struct so_artist {
    u32 folded, key, name /* the spelling shown */, names, first /* album */, albums, tracks, added, start, sort, genres, cover, into /* name */, votes;
    u32 flags, sign /* a hash of its name and key, which does not depend on its row */;
} so_artist;
enum { B_DIRTY = 1, B_LOOSE = 2, B_HERE = 4, B_HIRES = 8, B_LIKED = 16, B_MANY = 32, B_LISTED = 64,
    B_GUESS = 128 /* only while rebuilding: may be the number of another album */ };
typedef struct so_album {
    u64 length;
    u32 title, who /* NAMES; 0: several artists */, artist /* as written */, genres, label, sort_title, cover /* a track */, start;
    u32 tracks, added, plays, last, likes;
    u32 first /* part */, artist_id, artist_next, artist_before, family, into /* part */, votes;
    u16 year, discs, kbps, format, families, flags;
    u32 tie /* the key of its first track */, sign /* a hash of its title and artist, which does not depend on its row */;
} so_album;
typedef struct so_genres { u32 text, first /* the first one alone */; u32 families; } so_genres; // a genre text from the tags, which may name several
typedef struct so_format { u32 rate; u8 codec, bits, channels, lossless; } so_format;
_Static_assert(sizeof(so_track) == 64 && sizeof(so_more) == 60 && sizeof(so_part) == 64 && sizeof(so_album) == 112, "a snapshot holds these");

enum { TRACKS, MORE, PARTS, SETS, FAMILIES, FOLDERS, NAMES, CREDITS, ARTISTS, ALBUMS, GENRES, FORMATS, TABLES };
enum { MAP_TEXT, MAP_KEY, MAP_PART, MAP_SET, MAP_FAMILY, MAP_FOLDER, MAP_NAME, MAP_ARTIST, MAP_GENRES, MAP_FORMAT, MAPS };
enum { TRACK_ADDED /* only those without an album: the others go with it */, TRACK_NAME, ALBUM_ADDED, ALBUM_NAME, ALBUM_ARTIST, ALBUM_YEAR, ARTIST_NAME,
    ARTIST_ADDED, ARTIST_COUNT, ORDERS };

// ---- What the user changes: lists whose entries can come back ----
// born, dead: the change that added or removed it, while that can be undone. when: the date, only in L_RECENT; 0: not known
typedef struct so_entry { u32 id, born, dead, when; u8 kind; } so_entry;
enum { L_PINS, L_LIKED = SOTTO_LIKED, L_RECENT, L_SEARCHES, L_SAVED /* albums */, L_FIRST /* the first playlist */ };
typedef struct so_list {
    so_entry *entry;
    u32 count, room, live;
    u32 title, key, deleted; // deleted: by this change; UINT32_MAX: for good
    bool can_edit, exists, summed;
    u64 length;              // of the tracks, when summed
    u32 covers, cover[6], epoch;
} so_list;
enum { C_NONE, C_ENTRIES, C_MOVE, C_TITLE, C_DELETE };
typedef struct so_change { u32 number, type, list, title; } so_change;
#define SO_CHANGES 32

typedef struct so_note { u32 key, size; char *value; } so_note; // has its own memory: some change often, and texts stay until the library is closed
typedef struct so_queue_ { u32 *at; u32 count, room; } so_u32s;

struct so_library {
    so_table table[TABLES];
    so_map map[MAPS];
    so_order order[ORDERS];
    so_texts texts;
    u64 trash[16];           // edits go here when there is no memory
    bool broken;             // memory ran out in the middle of a change: rows are safe to read, but nothing is changed or saved any more
    bool rebuilt;            // made from the plain sections: what the user did is here, but the music only comes with an import of everything
    u8 recovering; so_u32s renamed; // while rebuilding: kind << 28 | number in a record, then the number it has now
    u32 when;                // the date of what comes into Recent next
    so_u32s pictures; bool pictures_lost; // tracks whose cover has another picture, for so_library_covers_changed. pictures_lost: all may have
    so_u32s homes; // while rebuilding, for each part: the album that one of its tracks was on
    bool saves_albums, replaying, unsearched; // unsearched: memory ran out for the search index, so not everything is found
    bool early;              // a search does not wait: it answers with what is in the index
    u32 indexed[4];          // tracks, albums, artists, playlists: those before this row are in the search index
    so_u32s families, albums, artists; // those that must be made again
    u64 credit;              // how many tracks may be looked at to do so
    u32 free_credit;         // the first free row of CREDITS; next leads to the others
    u32 epoch;               // goes up when albums change
    i64 failed;              // when writing a snapshot last failed
    so_list *lists; u32 list_count, list_room;
    so_change change[SO_CHANGES]; u32 changes; // the number of the last one
    so_note *notes; u32 note_count, note_room;
    u8 section[4], shown[4];
    void (*changed)(void *user, so_change_type type, u32 kind, sotto_id id); void *changed_user;
    void (*before_group)(void *user);                  // with changed_user
    so_store *store;
    u64 snapshot_bytes, unused; // unused: bytes of texts that nothing uses any more, since the last snapshot
    u64 number, base;        // number: of the next record; base: of the first one after the snapshot. Lost records leave a gap in the numbers
    u64 hole, from;          // hole: the first number that is missing (UINT64_MAX: none); records before from are not applied again
    u64 mine, copied; u32 made; // mine: after the last record of something the user made; copied: the copy has everything up to here; made: changes since then
    bool marked, lost, foreign; // foreign: what is in the store was written by something else
    u32 saved_rows;          // tracks in the last snapshot; those that came later are known only from the journal
    u32 redo;                // tracks that came or went since the last snapshot: opening has to repeat that work
    struct so_library_save *saving;
    bool opening; // until it is open, every allocation must succeed: it opens completely or not at all
    bool save_soon, only_here; // only_here: until the next snapshot, memory has something that does not follow from the store
    bool importing; so_u32s touched; // touched: what the user changed since the import began, as kind << 28 | id
    u8 *record; u32 record_size, record_room; bool record_failed; u32 record_type;
    so_index *index[4]; so_lines *lines; so_scratch *scratch; // tracks, albums, artists, playlists
    u32 *work; u32 work_room;    // for short use, inside one function
    struct so_tiles *tiles;
};

// ---- Memory (library_memory.c) ----
bool so_piece_own(so_library *l, so_piece *p, u32 size);   // makes it writable, with at least this size; new bytes are zero
void so_piece_share(so_piece *p);
void so_piece_drop(so_piece *p);
u32 so_add_row(so_library *l, u32 table);                  // 0: no memory
static inline void *so_row(const so_table *t, u32 i) { return t->piece[i / SO_ROWS].at + (size_t)(i % SO_ROWS) * t->size; }
static inline u32 *so_piece_users(const so_piece *p) { return (u32 *)(void *)(p->at - 16); }
static inline void *so_edit_row(so_library *l, u32 table, u32 i) {
    so_piece *p = &l->table[table].piece[i / SO_ROWS];
    if ((p->mapped || *so_piece_users(p) > 1) && !so_piece_own(l, p, p->size)) return l->trash;
    return so_row(&l->table[table], i);
}
#define SO_ROW(type, name, TABLE) \
    static inline const type *name(const so_library *l, u32 i) { return so_row(&l->table[TABLE], i); } \
    static inline type *name##_edit(so_library *l, u32 i) { return so_edit_row(l, TABLE, i); }
SO_ROW(so_track, track, TRACKS) SO_ROW(so_more, more, MORE) SO_ROW(so_part, part, PARTS) SO_ROW(so_set, set, SETS) SO_ROW(so_family, family, FAMILIES)
SO_ROW(so_folder, folder, FOLDERS) SO_ROW(so_name, name, NAMES) SO_ROW(so_credit, credit, CREDITS) SO_ROW(so_artist, artist, ARTISTS)
SO_ROW(so_album, album, ALBUMS) SO_ROW(so_genres, genres, GENRES) SO_ROW(so_format, format, FORMATS)
static inline u32 so_count(const so_library *l, u32 table) { return l->table[table].count; }
static inline const char *text(const so_library *l, u32 t) { return (const char *)l->texts.chunk[t >> 16].at + (t & 0xffff); }
static inline so_str text_of(const so_library *l, u32 t) { return so_str_of(text(l, t)); }
u32 so_text_add(so_library *l, so_str s);                  // 0 for an empty one
u32 so_text_intern(so_library *l, so_str s);               // the same number for the same text
void so_text_begin(so_library *l);                         // the empty text, number 0
u32 so_text_known(const so_library *l, so_str s);          // 0: was never interned
u32 so_map_next(const so_map *m, u32 hash, u32 *at);       // rows under a hash, one by one, 0 at the end; *at starts at 0
bool so_map_put(so_library *l, u32 map, u32 hash, u32 row);
void so_map_remove(so_library *l, u32 map, u32 hash, u32 row);
static inline u32 so_mix(u32 a, u32 b) { u64 v = (u64)a << 32 | b; return (u32)so_hash(&v, 8, 7); }
static inline u32 so_hash_of(so_str s) { return (u32)so_hash(s.at, s.size, 0); }
bool so_push(so_library *l, so_u32s *v, u32 value);
u32 *so_work(so_library *l, u64 count);                    // NULL: no memory
typedef int (*so_comparison)(const so_library *l, const void *with, u32 a, u32 b);
void so_sort(const so_library *l, const void *with, u32 *ids, u32 count, u32 *aside /* as many */, so_comparison compare); // equal ones keep their order
void so_library_free_all(so_library *l);

// ---- Orders (library_memory.c; the comparison is in lists.c) ----
int so_compare(const so_library *l, u32 order, u32 a, u32 b);
void so_order_put(so_library *l, u32 order, u32 id);       // with the row as it is now
void so_order_remove(so_library *l, u32 order, u32 id);    // before the row is changed
bool so_order_ready(so_library *l, u32 order, u32 moving); // whether so_order_again() is faster for this many, and has the memory for it
void so_order_again(so_library *l, u32 order, u32 artist); // after an artist was renamed: puts the albums of the artist in their new places
static inline int so_by_text(const so_library *l, u32 a, u32 b) { return a == b ? 0 : strcmp(text(l, a), text(l, b)); }
#define DIFFERS(a, b) do { if ((a) != (b)) return (a) < (b) ? -1 : 1; } while (0)
const char *so_tile_name(u32 kind, u32 id);                // of a genre or a decade
u32 so_start_of(so_str s, bool article);                   // the first four bytes of the sort key

// ---- Tracks, albums, artists (library_albums.c) ----
u32 so_put_track(so_library *l, u32 row, const so_track_in *t, u32 added); // row 0: adds one. Returns the row; 0: no memory. Does not write the record
// When a library is rebuilt: uses this number if it is free. Returns the artist; 0: no memory.
u32 so_put_name(so_library *l, u32 artist, so_str name, so_str key);
void so_link(so_library *l, u32 track);                    // the track is there: puts it into its part, the orders and the index
void so_unlink(so_library *l, u32 track);
void so_settle(so_library *l);                             // updates all albums and artists that need it
void so_settle_some(so_library *l, u32 tracks);
#ifdef SO_TEST
extern u32 so_import_every;
#endif
void so_assign(so_library *l, u32 part, u32 album);
u32 so_album_free(so_library *l, u32 id); // this row when no album is in it, else a new one
u32 so_album_row(so_library *l, u32 id); // while rebuilding: the row for an album that had this number, or a new one when it is taken
void so_album_changed(so_library *l, u32 album);
void so_rebuild(so_library *l);                            // makes everything again that follows from tracks, parts and names
u32 so_album_now(const so_library *l, u32 id);             // the album that took the place of this one; 0: there is none
u32 so_artist_now(const so_library *l, u32 id);
u32 so_album_order(so_library *l, u32 id, u32 *out, u32 room); // its tracks in order: album->tracks of them
int so_compare_tracks(const so_library *l, const void *none, u32 a, u32 b); // inside an album
static inline u32 so_stamp_of(u64 size, i64 modified) { u64 v[2] = { size, (u64)modified }; return (u32)so_hash(v, sizeof v, 0); }
u32 so_first_artist(so_str artist, so_str *guests);        // the size of "A" in "A feat. B"
so_str so_before_joint(so_str s); // "A" of "A & B"
so_str so_main_artist(const so_track_in *t, bool *given);
void so_votes_for(so_library *l, u32 from, u32 to);
void so_home(so_library *l, u32 part_, u32 album_);
u32 so_part_hash(const so_part *p);
void so_own_all(so_library *l);
bool so_is_no_album(so_str title); // none, or a word for none
bool so_can_be_in(const so_library *l, u64 list, u32 kind, u64 id);
u32 so_disc_of(so_str *name);                              // cuts "(CD 2)", "Disc 2" off the end and returns 2; 0: there is none
void so_folder_of(so_str path, so_str *folder, so_str *file);
static inline bool so_is_loose(const so_library *l, u32 t) { return part(l, track(l, t)->part)->flags & P_LOOSE; } // in no album
static inline bool so_there(const so_library *l, u32 t) { return t && t < so_count(l, TRACKS) && track(l, t)->part && !(track(l, t)->flags & T_GONE); }
// A row that waits for its track. It only has the hash of the key (in size and stamp), the album the track was on (in
// record), and what the user did.
static inline bool so_waits(const so_library *l, u32 t) { return !track(l, t)->part && !track(l, t)->key && (more(l, t)->size || more(l, t)->stamp); }
static inline u64 so_waits_for(const so_library *l, u32 t) { return (u64)more(l, t)->stamp << 32 | more(l, t)->size; }
static inline u32 so_track_album(const so_library *l, u32 t) { u32 a = part(l, track(l, t)->part)->album; return album(l, a)->flags & B_LOOSE ? 0 : a; }
static inline u32 so_track_artist(const so_library *l, u32 t) { return name(l, track(l, t)->name)->artist; }

// ---- Records (library_records.c) ----
enum { R_TRACK = 1, R_GONE, R_BACK, R_ALBUMS, R_PLAYED, R_LIST, R_PLAYLIST, R_NOTE, R_HOME, R_GAIN, R_HERE, R_LYRICS, R_TWIN, R_ALBUM, R_MOVE, R_LENGTH,
    R_ASSIGN, R_WHO, R_MARK /* the number of the next one, first in each group */, R_WHEN /* the date of what the next one puts into Recent */ };
void so_record(so_library *l, u32 type);                   // starts one; does nothing during replay
void so_record_number(so_library *l, u64 v);
void so_record_text(so_library *l, so_str s);
bool so_record_end(so_library *l);                         // false: no memory, so nothing may be changed
void so_encode(so_library *l, const so_track_in *t);       // into the record
typedef struct so_bytes { const u8 *at, *end; } so_bytes;
u64 so_read_number(so_bytes *b);                           // 0 at the end: a field that was added later
so_str so_read_text(so_bytes *b);
void so_decode(so_bytes *b, so_track_in *t);
#define SO_NAMES_ROOM 4096
void so_track_back(const so_library *l, u32 t, so_track_in *out, char names[SO_NAMES_ROOM]); // the track as it came in, as far as the rows still know it

// ---- Lists (library_lists.c) ----
void so_splice(so_library *l, u32 list, u32 at, u32 remove, const u32 *ids, const u8 *kinds, u8 kind, u32 count, u32 change);
void so_move_entry(so_library *l, u32 list, u32 from, u32 to, u32 change);
void so_find_dates(so_library *l);
u32 so_visible(const so_library *l, u32 kind, u32 id);     // the row that stands for it now; 0: nothing to show
bool so_new_lists(so_library *l);
bool so_set_playlist(so_library *l, u32 list, bool exists, bool can_edit, so_str title, so_str key); // makes it when it is not there
bool so_replace_entries(so_library *l, u32 list, const u32 *ids, u32 count); // as the server says; also writes the record
void so_put_note(so_library *l, so_str key, so_str value);
char *so_note_copy(so_str value); // NULL: no memory
void so_notes_free(so_note *n, u32 count);
void so_add_play(so_library *l, u32 t, u32 when, bool counts);
void so_put_here(so_library *l, u32 t, bool here);
void so_put_length(so_library *l, u32 t, u32 ms);
void so_put_lyrics(so_library *l, u32 t, so_str words);
void so_write_lists(so_library *l);                        // into the record
void so_read_lists(so_library *l, so_bytes *b);
void so_replace_track(so_library *l, u32 from, u32 to);    // in every list
bool so_touched(const so_library *l, u32 since, u32 kind, u32 id); // since: an earlier touched.count
bool so_set_heart(so_library *l, u32 list, u32 kind, u32 id, bool in); // as the server says; also writes the record
void so_set_member(so_library *l, u32 list, u32 kind, u32 id, bool in); // liked tracks and saved albums, as the server says
sotto_list *so_list_new(u32 kind, u32 count, bool mixed);
sotto_list *so_list_entries(so_library *l, u32 list, bool last_first, u32 limit); // those that can be shown, each once, as they are now
sotto_list *so_list_tiles(so_library *l, u32 kind);
u32 so_track_cover(const so_library *l, u32 track);
u32 so_decade(u32 year);
bool so_album_shown(const so_library *l, u32 album); // false: the server has it, but it is not saved
void so_tiles_free(struct so_tiles *s);
u32 so_track_with_key(const so_library *l, so_str key);
u32 so_row_waiting(const so_library *l, so_str key);       // 0: none, or two that cannot be told apart
u32 so_part_with_key(const so_library *l, so_str key);

// ---- Search (library_search.c) ----
void so_index_words(const so_library *l, u32 what, u32 id, so_str out[SO_INDEX_FIELDS]); // of a track, album, artist or playlist
// Sets the bits of the rows with these words, as far as they are in the index, and returns the first row that is not.
// Needs l->scratch.
u32 so_index_rows(so_library *l, u32 what, so_str find, bool forgive, u32 *in, u32 count);
void so_index_track(so_library *l, u32 t, bool there);
void so_index_album(so_library *l, u32 a);
void so_index_artist(so_library *l, u32 a);
void so_index_playlist(so_library *l, u32 p);
void so_index_weigh(so_library *l, u32 track);

// ---- Genres (genres.c) ----
#define SO_FAMILIES 14
extern const char *const so_family_name[SO_FAMILIES + 1];  // by id, from 1
u32 so_genre_families(so_str genres);                      // bits 1 << (id - 1), the first genre's own family also in bits 16 and up
#endif
