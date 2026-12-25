// What the audio files share among themselves: the reader, the decoder interface, and the parts of the player that only
// devices use. Not for applications: the public interface is audio.h.
#pragma once
#include "audio.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>

#define AE_LIKELY(x) __builtin_expect(!!(x), 1)
#define AE_UNLIKELY(x) __builtin_expect(!!(x), 0)

// The only way a decoder reaches a file. It never reads past the end and never hands out bytes it has not filled.
typedef struct ae_reader {
    ae_io io;
    uint64_t pos;    // file offset of the next byte to hand out
    // Two buffers, because opening a file jumps between its start and its end, and each jump may cost a network request.
    uint8_t *buf, *old;
    size_t cap;
    uint64_t buf_at, old_at; // file offset of buf[0]
    size_t buf_n, old_n;
    bool failed;     // the storage reported an error; nothing more is read until this is cleared
    _Atomic bool stopped; // ae_source_interrupt was called: reads give up
    bool owned;      // ae_reader_free must call io.close
} ae_reader;
ae_result ae_reader_init(ae_reader *r, const ae_io *io);
void ae_reader_free(ae_reader *r);
size_t ae_reader_read(ae_reader *r, void *out, size_t n); // returns less than n only at the end or on error
// Shows the next bytes without moving on. want is at most AE_PEEK_MAX. *got may be less than want, and also MORE.
const uint8_t *ae_reader_peek(ae_reader *r, size_t want, size_t *got);
bool ae_reader_skip(ae_reader *r, uint64_t n);
void ae_reader_seek(ae_reader *r, uint64_t pos);
#define AE_PEEK_MAX 16384
#define AE_READER_BUFFER 32768

static inline uint16_t rd_le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint16_t rd_be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t rd_le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint32_t rd_be32(const uint8_t *p) { return p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24; }
// The "synchsafe" numbers of ID3: 7 bits in each byte.
static inline uint32_t rd_safe32(const uint8_t *p) { return (p[0] & 127u) << 21 | (p[1] & 127u) << 14 | (p[2] & 127u) << 7 | (p[3] & 127u); }
static inline uint64_t rd_le64(const uint8_t *p) { return rd_le32(p) | (uint64_t)rd_le32(p + 4) << 32; }
static inline uint64_t rd_be64(const uint8_t *p) { return rd_be32(p + 4) | (uint64_t)rd_be32(p) << 32; }

// The sample types a decoder can give: 16-bit integers, 32-bit integers with the sound in the upper bits, or floats.
typedef enum ae_kind { AE_KIND_S32, AE_KIND_F32, AE_KIND_F64, AE_KIND_S16 } ae_kind;
static inline size_t ae_kind_size(ae_kind k) { return k == AE_KIND_F64 ? 8 : k == AE_KIND_S16 ? 2 : 4; }
typedef struct ae_block {
    ae_kind kind;
    size_t frames;
    size_t stride;                   // samples from one frame to the next; 0: one sample repeated, which means silence
    int shift;                       // AE_KIND_S32 only: each sample must still be shifted left by this
    const void *ch[AE_MAX_CHANNELS]; // first sample of each channel
} ae_block;

typedef struct ae_decoder ae_decoder;
typedef struct ae_decoder_ops {
    bool (*probe)(const uint8_t *head, size_t n);
    ae_result (*open)(ae_decoder *d);
    // Gives the next run of samples, valid until the next call on this decoder: AE_OK with frames > 0, AE_END or an
    // error.
    ae_result (*decode)(ae_decoder *d, ae_block *b);
    // Goes to *frame or to a place before it, and sets *frame to where the next decode starts.
    ae_result (*seek)(ae_decoder *d, uint64_t *frame);
    void (*close)(ae_decoder *d);
} ae_decoder_ops;
struct ae_decoder {
    const ae_decoder_ops *ops;
    ae_reader rd;
    ae_info info;
    ae_kind kind;
    uint64_t damaged; // frames replaced by silence so far
    bool unchecked;   // the format has no checksums, so a broken packet can pass for a good one
    void *state;
};
extern const ae_decoder_ops ae_dec_ffmpeg;
extern const float ae_silence[2];
static inline void ae_block_silence(ae_block *b, uint32_t channels, size_t frames) {
    b->kind = AE_KIND_S32; b->frames = frames; b->stride = 0; b->shift = 0;
    for (uint32_t c = 0; c < channels; c++) b->ch[c] = ae_silence;
}
static inline void ae_block_interleaved(ae_block *b, ae_kind kind, const void *p, uint32_t channels, size_t frames) {
    size_t size = kind == AE_KIND_F64 ? 8 : 4;
    b->kind = kind; b->frames = frames; b->stride = channels; b->shift = 0;
    for (uint32_t c = 0; c < channels; c++) b->ch[c] = (const uint8_t *)p + c * size;
}
// The longest silence that replaces one lost part, so that a few forged bytes cannot ask for hours of it.
#define AE_MAX_GAP_SECONDS 10

void ae_convert(const ae_block *b, size_t from, size_t frames, uint32_t channels, ae_format format, void *out);

// The unconverted DSD of a file. A frame is one byte per channel, with the oldest bit on top.
typedef struct ae_dsd {
    // data: file offset of the first byte. frames: 0 if the file has no DSD that can be read this way. size: bytes that
    // must follow data.
    uint64_t data, frames, size;
    uint32_t block; // how many bytes of one channel follow each other
    bool turned;    // the file stores the oldest bit lowest
} ae_dsd;
#define AE_DSD_SILENCE 0x69
#define AE_DSD_STILL 16 // longer runs of 0x00 or 0xFF in one channel are not music but a hole in the file
size_t ae_dsd_mend(uint8_t *x, size_t frames, uint32_t channels, size_t from, size_t to);
bool ae_dsd_find(ae_reader *r, uint64_t at, const ae_info *i, ae_dsd *o);
bool ae_dsd_read(ae_reader *r, const ae_dsd *d, uint32_t channels, uint64_t at, uint8_t *out, size_t frames);
typedef enum { AE_DOP_24, AE_DOP_HIGH_IN_32, AE_DOP_LOW_IN_32 } ae_dop_width; // ALSA: S24_3LE, S32_LE, S24_LE
void ae_dop_pack(const uint8_t *dsd, size_t frames, uint32_t channels, ae_dop_width width, uint8_t *mark, uint8_t *out);

// Loudness (BS.1770)
typedef struct ae_loudness ae_loudness;
ae_loudness *ae_loudness_new(uint32_t rate, uint32_t channels);
bool ae_loudness_add(ae_loudness *l, const double *x, size_t frames);
double ae_loudness_result(ae_loudness *l, double *peak);
void ae_loudness_free(ae_loudness *l);

// Equaliser
typedef struct ae_biquad { double b0, b1, b2, a1, a2; } ae_biquad;
void ae_eq_design(const double *gains_db, uint32_t rate, ae_biquad *out, double *headroom);

// Prepares to continue, at output frame `to`, a conversion that began at input frame 0. Feed input from frame *from on,
// and discard the first *drop output frames: they only fill the filter.
void ae_resampler_place(ae_resampler *r, uint64_t to, uint64_t *from, uint64_t *drop);

// Stops decoding and closes every source. An output that is still open gets what is left, then silence.
// ae_player_destroy may follow much later.
void ae_player_empty(ae_player *p);

// Player functions for devices only

// The rate and channels a card should run at for what is heard now; both 0 if nothing is known yet.
void ae_player_asks(ae_player *p, uint32_t *rate, uint32_t *channels);
void ae_player_device_flags(ae_player *p, uint32_t why); // AE_WHY_NO_DEVICE, AE_WHY_SHARED_DEVICE or 0
void ae_player_device_runs(ae_player *p, uint32_t rate, uint32_t channels, ae_format format, bool exclusive);
ae_format ae_player_out_format(const ae_player *p);
ae_result ae_player_set_format(ae_player *p, ae_format format); // only while nothing renders
// True when the last rendering wrote the fading end of a sound that was cut off. Those frames are not in the count that
// ae_player_render returns.
bool ae_player_rang(ae_player *p);
bool ae_player_silent(ae_player *p);       // paused and faded out, or ended
uint64_t ae_player_buffered(ae_player *p); // frames decoded and not rendered yet

// What the player needs from its card now. FORMAT: the card must be opened with another format.
typedef enum { AE_CARD_NOTHING, AE_CARD_START, AE_CARD_STOP, AE_CARD_FORMAT } ae_card_need;
// What the card is doing. FILE: the output is a file, which takes everything at once. DOP: running with DoP, and kept
// open longer in a pause.
typedef enum { AE_CARD_OFF, AE_CARD_FILE, AE_CARD_ON, AE_CARD_DOP } ae_card_state;
// Sleeps until the player needs something from the card, or *signs is not 0.
ae_card_need ae_player_wait_card(ae_player *p, ae_card_state state, const _Atomic uint32_t *signs);
ae_card_need ae_player_card_need(ae_player *p); // the same without sleeping, for a card that is running
// The same without sleeping, for any state. *left: seconds until it is worth asking again; below 0: unknown.
ae_card_need ae_player_ask_card(ae_player *p, ae_card_state state, double *left);
// Fades out and stays silent until called with false, whatever the application asks for meanwhile. Used while the
// output is closed or changed.
void ae_player_hold(ae_player *p, bool on);
void ae_player_poke(ae_player *p, bool news); // wakes the thread in ae_player_wait_card; news: also tell the application to ask for events
// Like ae_player_accept_format. rate and channels are what the device really runs at after it was asked for for_rate
// and for_channels.
ae_result ae_player_accept_as(ae_player *p, uint32_t for_rate, uint32_t for_channels, uint32_t rate, uint32_t channels, bool dsd);
typedef enum { AE_DOP_OFF, AE_DOP_CANNOT, AE_DOP_ON } ae_dop; // OFF: not allowed. CANNOT: allowed, but this card cannot do it
void ae_player_dop(ae_player *p, ae_dop dop);
// True when the player's ring holds DSD; with next: when it is about to change to DSD. *rate is in DSD bytes per second
// and channel.
bool ae_player_wants_dop(ae_player *p, bool next, uint32_t *rate, uint32_t *channels);
// The card did not open for DoP with these values. Remembered until ae_player_dop is called or other values are refused.
void ae_player_dop_refused(ae_player *p, uint32_t rate, uint32_t channels);
size_t ae_player_render_dsd(ae_player *p, uint8_t *out, size_t frames, uint32_t channels); // like ae_player_render, for a ring of DSD
void ae_player_lost(ae_player *p); // the device is gone: the track goes back to the last sample that was heard
void ae_player_cold(ae_player *p); // the device stopped in the middle of the music: the next sound fades in
// The device was changed during a track: the track goes on from where it was, in the new format.
bool ae_player_change_device(ae_player *p, uint32_t for_rate, uint32_t for_channels, uint32_t rate, uint32_t channels);

// A card that is open for DoP. lib: the loaded ALSA library, or NULL for a test card that only keeps time. rate: DoP
// frames per second. lost is called on the card's own thread when the card stops working.
typedef struct ae_dop_card ae_dop_card;
ae_dop_card *ae_dop_open(void *lib, const char *name, uint32_t rate, uint32_t channels, double latency, ae_player *p, void (*lost)(void *), void *user);
ae_format ae_dop_format(const ae_dop_card *c);
#ifdef AE_TEST
extern const char *ae_test_cards; // read instead of /proc/asound
#define AE_CARDS ae_test_cards
#else
#define AE_CARDS "/proc/asound"
#endif
// How the driver describes the card that has this ALSA name now; with where, also the port it is plugged into. "" if
// unknown.
void ae_alsa_card(void *lib, const char *name, bool where, char out[256]);
// The highest rate and bit depth of that card. Both are left unchanged if it does not tell.
void ae_alsa_ask(void *lib, const char *name, uint32_t *rate, uint32_t *bits);
bool ae_dop_start(ae_dop_card *c);
void ae_dop_stop(ae_dop_card *c);
void ae_dop_close(ae_dop_card *c);
#ifdef AE_TEST
extern void (*ae_device_test_tap)(const void *samples, size_t frames, uint32_t rate, uint32_t channels); // gets every sample that the card gets
#endif
