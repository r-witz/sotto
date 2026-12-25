// Reads the tags, the length and the format of a music file and finds its cover, without decoding any sound. A file
// takes a few small reads. Files may be damaged or hostile, so every size found in them is checked.
#ifndef SO_TAGS_H
#define SO_TAGS_H
#include "base.h"
#include "../include/sotto.h"

// Any source of bytes. read copies up to `size` bytes from `offset` and returns how many; 0 at the end, negative on error.
typedef struct so_reader {
    void *user;
    i64 (*read)(void *user, u64 offset, void *buffer, size_t size);
    u64 size;
} so_reader;

typedef enum so_field {
    SO_TITLE, SO_ARTIST /* as displayed */, SO_ALBUM, SO_ALBUM_ARTIST, SO_GENRE /* several are separated by \x1f */, SO_LABEL, SO_COMPOSER,
    SO_ARTISTS /* one by one, separated by \x1f; empty when there is only one */, SO_SORT_ARTIST, SO_SORT_ALBUM_ARTIST, SO_SORT_ALBUM, SO_SORT_TITLE,
    SO_MB_TRACK /* the recording */, SO_MB_ALBUM, SO_MB_ARTIST /* several: \x1f */, SO_MB_ALBUM_ARTIST /* several: \x1f */,
    SO_LYRICS /* plain or LRC */, SO_COMMENT, SO_FIELDS
} so_field;

typedef struct so_tags {
    sotto_format format;
    u64 length_ms;              // 0: unknown
    u64 samples;                // the length at format.rate; 0: unknown
    bool length_exact;          // counted, or stated by the file; not an estimate
    bool video;                 // has moving pictures: a film, not music
    // Valid UTF-8 without control characters (lyrics keep their line breaks); empty when missing. They point into `memory`.
    so_str field[SO_FIELDS];
    u32 year;                   // of the original release if the file has it, otherwise of this one
    u32 track, tracks, disc, discs;
    bool compilation;
    // Gains in dB, peaks from 0 (1 is full scale); NAN when missing. R128 gains of Opus are converted to the ReplayGain
    // level (-18 LUFS).
    float track_gain, track_peak, album_gain, album_peak;
    // The embedded front cover, or another picture when none is marked as the front. These are positions in the file:
    // nothing is copied until so_tags_picture is called.
    u64 picture_at, picture_size;     // size 0: no picture
    bool picture_base64;              // the bytes are base64, as in Vorbis comments
    u64 picture_page; u8 picture_flow, picture_steps; // private to so_tags_picture
    void *memory;
} so_tags;

// Reads the tags of a file. The same rules apply to all formats:
// - Several artists are displayed as "A, B". SO_ARTISTS lists them one by one. They come from repeated values, from an
//   ARTISTS field, or from one text split at ";" and " / ". A text is never split at "/", "," or "feat." (AC/DC; Earth,
//   Wind & Fire).
// - A single genre text is split at ";", "/" and ",", except for a few names such as "Hip-Hop/Rap". The ID3 forms "17",
//   "(17)Rock" and "(RX)" become names.
// - "3/12" and "3 of 12" are a number and a total. The year is the first group of exactly 4 digits, or the start of a
//   date such as 20210504.
// - A format's own tags win over an ID3 tag in front of the file. In MP3 files the order is ID3v2, APE, Lyrics3, ID3v1.
//   This is decided per field: a field missing from one tag is taken from the next.
// - Text that is not Unicode is read as Windows-1252, unless all such text of the file together looks like
//   Windows-1251, Shift-JIS, GB2312 or EUC-KR.
// Returns SOTTO_OK, SOTTO_BAD_FILE, SOTTO_NOT_SUPPORTED (free-format MP3 and DFF with DST, which the audio engine
// cannot play), SOTTO_NO_MEMORY or the error of the reader. A file without tags is not an error. Call so_tags_free
// whatever the result.
i32 so_tags_read(const so_reader *file, so_tags *out);
void so_tags_free(so_tags *t);
// Reads the picture. The caller frees *out with so_free. A picture larger than `most` bytes gives SOTTO_BAD_FILE, no
// picture SOTTO_NOT_FOUND.
i32 so_tags_picture(const so_reader *file, const so_tags *t, size_t most, u8 **out, size_t *size);
// Whether the file name ends like that of a music file. The file is not opened.
bool so_tags_is_music(so_str path);

// Lyrics as lines, from plain text or LRC. LRC may have several times per line and an [offset:]; the times of single
// words are dropped. Lines and times share one block of memory, freed with so_free(lines).
typedef struct so_lyrics { u32 count; bool timed; u32 *times; const char **lines; } so_lyrics;
i32 so_lyrics_parse(so_str text, so_lyrics *out);
#endif
