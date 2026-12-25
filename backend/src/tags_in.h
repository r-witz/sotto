// Private to tags*.c: how the parsers read the file, how they report what they find, and one entry point per format.
// The public interface is in tags.h.
#ifndef SO_TAGS_IN_H
#define SO_TAGS_IN_H
#include "tags.h"

// What a value is for: a field of tags.h, or one of these, which are collected as text and turned into numbers at the end.
// iTunSMPB is the tag in which iTunes stores the padding of the encoder.
enum { SO_DATE = SO_FIELDS, SO_FIRST_DATE /* of the original release */, SO_TRACK, SO_TRACKS, SO_DISC, SO_DISCS, SO_COMPILATION,
       SO_TRACK_GAIN, SO_TRACK_PEAK, SO_ALBUM_GAIN, SO_ALBUM_PEAK, SO_TRACK_R128, SO_ALBUM_R128, SO_SMPB /* iTunSMPB */, SO_WHATS, SO_NOTHING = 255 };
// SO_LATIN stands for any encoding older than Unicode; which one is guessed at the end. SO_UTF16 takes the byte order
// from the byte order mark, or guesses it when there is none.
typedef enum so_coding { SO_LATIN, SO_UTF16, SO_UTF16BE, SO_UTF8, SO_UTF16LE } so_coding;
typedef struct so_value { u8 what, rank; bool sure /* known to be UTF-8 */; u32 at, size; } so_value;
typedef struct so_window { u8 *p; size_t room, have; u64 at; } so_window; // a part of the file in memory: `have` bytes from `at`

typedef struct so_in {
    const so_reader *file;
    so_tags *out;
    i32 problem;                    // why reading stopped: out of memory, an error of the reader, or music that cannot be played
    u32 reads_left; u64 bytes_left; // limits, so that a file whose offsets run in circles comes to an end
    so_window window, other;        // `other` is the window before the last jump, as many formats jump back and forth
    u8 *copy; size_t copy_room;     // holds bytes that are not contiguous in the file
    u8 kind;                        // the base rank of the tag being read, a multiple of 4. The value with the lowest rank wins
    so_value *value; u32 values, value_room;
    char *text; u32 text_size, text_room;
    u64 samples; u32 clock;         // the length is samples / clock seconds; clock 0: use the sample rate
    u64 sound;                      // size of the music data in bytes, to compute the bit rate; 0: unknown
    u64 held;                       // samples in that data, including those trimmed at both ends; 0: same as `samples`
    u32 kbps;                       // set when all frames have the same bit rate; 0: computed from `sound` and `held`
    // Bits per second as stated by the file. Preferred when the computed rate is close to it, because `sound` also
    // counts some container overhead.
    u64 told;
    u8 picture_rank;                // of the picture found so far, 1 is the best; 0: none yet
} so_in;

// ---- The file (tags.c) ----
const u8 *so_get(so_in *in, u64 at, size_t size);                // `size` bytes, or NULL if the file has fewer. Valid until the next read
size_t so_some(so_in *in, u64 at, size_t most, const u8 **out);  // the same, but returns how many there are, up to `most`

// A flow reads bytes that belong together but may be scattered in the file. SO_UNSYNC undoes the unsynchronisation of
// ID3: it drops the zero that was inserted after each 0xff.
typedef enum so_flow_kind { SO_PLAIN, SO_PAGES /* one packet of an Ogg file */, SO_UNSYNC /* ID3 */ } so_flow_kind;
typedef struct so_flow {
    so_in *in;
    u64 at, left;                   // file position of the next byte, and how many bytes are contiguous from there
    u64 page, next; u32 serial; u8 lace, laces; // Ogg: start and end of the page, and the next entry of its lacing table
    bool ends;                      // Ogg: the packet ends on this page
    bool escaped;                   // ID3: the last byte was 0xff
    u8 kind;
} so_flow;
const u8 *so_flow_get(so_flow *f, size_t size);                  // like so_get, then moves past the bytes
size_t so_flow_some(so_flow *f, size_t most, const u8 **out);    // like so_some, then moves past the bytes
bool so_flow_skip(so_flow *f, u64 size);
bool so_page_turn(so_flow *f);                                   // tags_ogg.c: moves to the part of the packet on the next page
bool so_page_at(so_flow *f);                                     // tags_ogg.c: completes a flow with only `at` and `page` set

// ---- What was found (tags.c) ----
void so_put(so_in *in, u32 what, u32 rank, so_coding coding, const void *bytes, size_t size); // zeros separate several values
void so_put_flow(so_in *in, u32 what, u32 rank, so_coding coding, so_flow *f, u64 size);       // the same from a flow, which moves past the text
void so_put_number(so_in *in, u32 what, u32 number, u32 of);
void so_put_gain(so_in *in, u32 what, double value);
enum { SO_PICTURE_BASE64 = 1, SO_PICTURE_BLOCK = 2 /* the picture follows a FLAC picture header */ };
void so_put_picture(so_in *in, u32 type, const so_flow *at, u64 size, u32 steps); // type as in ID3: 3 is the front cover
static inline void so_length(so_in *in, u64 samples, u32 clock, bool exact) { in->samples = samples; in->clock = clock; in->out->length_exact = exact; }
void so_format(so_in *in, u32 codec, u32 rate, u32 bits, u32 channels, bool lossless);
// Finds what a named field is for. Used for Vorbis comments, APE, TXXX, MP4, ASF and Matroska, where "ALBUMARTIST",
// "Album Artist" and "WM/AlbumArtist" all mean the same. SO_NOTHING when the name is unknown.
u32 so_what(const void *name, size_t size, u32 *rank);

// ---- Text (tags_text.c) ----
u32 so_from_utf16(const u8 *p, size_t size, bool *big, char *out); // returns the size, at most size / 2 * 3. A byte order mark corrects *big
bool so_utf16_is_big(const u8 *p, size_t size);                  // guesses the byte order of text without a mark
// 0: ASCII. -1: not UTF-8. 2: UTF-8, perhaps with a few broken characters. 1: the same, but with two-byte characters
// only, which short words in an old Asian encoding can resemble.
int so_utf8_check(const u8 *p, size_t size);
typedef enum so_code_page { SO_WINDOWS_1252, SO_WINDOWS_1251, SO_SHIFT_JIS, SO_GB2312, SO_EUC_KR } so_code_page;
so_code_page so_guess_page(const u8 *p, size_t size);            // for text that is not UTF-8
so_code_page so_guess_east(const u8 *p, size_t size);            // one of the last three, or SO_WINDOWS_1252
size_t so_from_east(so_code_page page, const u8 *p, size_t size, char *out);
size_t so_from_page(so_code_page page, const u8 *p, size_t size, char *out); // to UTF-8, at most 3 * size bytes
size_t so_from_base64(u8 *p, size_t size);                       // in place; returns the size
const char *so_genre_name(u32 number);                           // the ID3v1 genre, or NULL

// ---- Formats. `at` is where the format starts in the file ----
u64 so_id3v2(so_in *in, u64 at);                                 // returns the end of the tag, or `at` when there is none
u64 so_tail(so_in *in, u64 from, u64 end);                       // reads the tags at the end of the file; returns where the music ends
bool so_wants_tail(const so_in *in);                             // whether fields are missing that a tag at the end may have
// The number of samples without padding, from iTunSMPB. 0 when the file has none, or when it does not fit: music and
// padding together must be `all` samples, give or take `off`.
u64 so_smpb(const so_in *in, u64 all, u64 off);
u64 so_flac_info(so_in *in, const u8 *info);                     // STREAMINFO, 34 bytes; returns the samples, 0: unknown
u32 so_opus_head(so_in *in, const u8 *head, size_t size);        // returns the number of samples to skip at the start
void so_aac_setup(sotto_format *f, const u8 *setup, size_t size);
u32 so_wave_format(so_in *in, const u8 *format, size_t size);    // WAVEFORMATEX, at least 16 bytes; returns its format tag
bool so_mpeg(so_in *in, u64 at, bool search);                    // MP3, AAC, AC-3, DTS; false: none of them
bool so_flac(so_in *in, u64 at);
bool so_ogg(so_in *in, u64 at);
bool so_mp4(so_in *in, u64 at);
bool so_matroska(so_in *in, u64 at);
bool so_asf(so_in *in, u64 at);
bool so_riff(so_in *in, u64 at);                                 // and RF64, W64, AIFF, CAF, DSF, DFF, AU
bool so_wavpack(so_in *in, u64 at);
bool so_other(so_in *in, u64 at);                                // APE, Musepack, TTA, TAK

// a * b / c, rounded. 0 (unknown) when the result is larger than any real length.
static inline u64 so_scale(u64 a, u64 b, u64 c) { double v = (double)a * (double)b / (double)c + 0.5; return v < 1e15 ? (u64)v : 0; }
static inline u32 so_l24(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16; }
static inline u32 so_b24(const u8 *p) { return (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]; }
static inline bool so_is(const u8 *p, const char *four) { return !memcmp(p, four, 4); }
// Reads bits, the highest of each byte first. Past the end it reads zeros.
typedef struct so_bits { const u8 *p; size_t size, bit; } so_bits;
static inline u32 so_take(so_bits *b, u32 count) {
    u32 v = 0;
    for (; count; count--, b->bit++) v = v << 1 | (b->bit / 8 < b->size ? b->p[b->bit / 8] >> (7 - b->bit % 8) & 1u : 0);
    return v;
}
#endif
