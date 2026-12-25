// What library_records.c, library_save.c and library_open.c share: the format of a snapshot on the disk.
#ifndef SO_LIBRARY_SAVE_H
#define SO_LIBRARY_SAVE_H
#include "library_data.h"

// ---- The sections of a snapshot ----
// The version of the sections with rows, maps and orders: see "Rows of older versions" in library_open.c. A library
// with an unknown version is rebuilt from the plain sections.
#define FORMAT 4u
// The version of the rules by which albums and artists follow from the tracks. If it differs, they are made again when
// the library opens.
#define DERIVED 1u
enum { S_TABLE = 0x01, S_MAP = 0x20, S_ORDER = 0x40, S_TEXT = 0x60, S_META = 0x70, S_LISTS, S_NOTES, S_ROWS, S_KEPT }; // the last four are plain: see below
#define SECTION(kind, i) ((u32)(kind) << 24 | (i))
typedef struct so_meta {
    u32 format, derived, chunks, free_credit;
    u32 rows[TABLES], row_size[TABLES], maps, orders, saves_albums;
    u8 section[4], shown[4];
    u32 layout, rebuilt;
    u64 number, mine, copied;
} so_meta;
// A number made from the sizes and places of all fields in the rows. When it stops the build, a row was changed: see
// "Rows of older versions" in library_open.c, then put the new number here.
#define THE_LAYOUT 1792671857

// ---- What the user made, in a form that every version can read ----
// The sections above hold the rows as they lie in memory: quick to open, but useless to a version with other rows. So
// every snapshot also has these plain sections, which do not depend on our structs. Without the quick ones, the library
// is rebuilt from them and from the journal, and then the music is imported again.
//   ROWS   32 bytes for each track: the hash of its key, and what is known of it. When the key comes in again, it gets
//          its old row.
//   KEPT   by name: tracks that are in a list, were played or were downloaded from a server; artists; copies of LISTS
//          and NOTES.
//   LISTS  0: playlists, likes, pins and so on, as row numbers. 1: the number, hash and album of the tracks in them. 2:
//          the names of artists.
//   NOTES  settings.
// Any of them may be missing. The numbers of the types and the order of the fields never change. New fields go at the
// end; old versions skip types they do not know.
enum { K_COUNTS = 1, K_HOME, K_ARTIST, K_TRACK, K_LISTS, K_NOTES, K_NOW, K_ROW };
enum { F_THERE = 1, F_HERE = 2, F_LIKED = 4, F_COMPILATION = 8, F_LOSSLESS = 16 };
#define TEXTS 12u // in a K_TRACK

// What ROWS says about a track, in 32 bytes.
typedef struct so_old_row { u64 key; u32 added, album, plays, last, length /* measured: ms << 2, or 0; O_... */; i16 gain; u16 peak; } so_old_row;
_Static_assert(sizeof(so_old_row) == 32 && offsetof(so_old_row, last) == 20 && offsetof(so_old_row, gain) == 28, "is on disks and can never change");
enum { O_HERE = 1, O_LIKED = 2 };

// ---- The copy ----
typedef struct so_copy { u32 magic, version; u64 number, mine, hash; } so_copy; // followed by the parts of KEPT, each with its size (4 bytes) before it
_Static_assert(sizeof(so_copy) == 32, "is on disks and can never change");
#define MAGIC 0x656e696du // "mine"
static inline u64 hash_of_copy(const so_copy *head, const u8 *rest, size_t size) { return so_hash(rest, size, so_hash(head, offsetof(so_copy, hash), 1)); }

// ---- Applying records again (library_records.c) ----
// How far beyond the existing rows a record may refer: the records before it may be lost.
#define MOST_AHEAD (l->recovering ? 1u << 20 : 100000u)
enum { OVER = 8 }; // added to a kind: the old number is one in the copy, not one in the journal
bool so_make_rows(so_library *l, u32 table, u32 count);
void so_put_old_row(so_library *l, u32 t, const so_old_row *x);
void so_forget_key(so_library *l, u32 t, u64 now);
void so_rename_in(so_library *l, u32 kind, u32 old, u32 now);
u32 so_renamed(const so_library *l, u32 kind, u32 id);
void so_replay(void *user, u32 type, const void *bytes, u32 size);
#endif
