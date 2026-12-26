// Audio engine: opens music files, decodes them exactly, and plays them without gaps.
//
// Two levels, usable apart:
//   ae_source   one open file. It gives exact samples, one call at a time, on your thread.
//   ae_player   a queue of two sources (current and next), a decoding thread and a real-time output side.
//
// Rules that hold everywhere: files are only read, never written. There is no global state. Every size that comes from
// a file is checked. A damaged part of a file becomes silence.
#ifndef AE_H
#define AE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(AE_SHARED) && defined(__GNUC__)
#define AE_API __attribute__((visibility("default")))
#else
#define AE_API
#endif

#define AE_MAX_CHANNELS 8
#define AE_MIN_RATE 1000
#define AE_MAX_RATE 6144000 // DSD1024 as PCM
#define AE_UNKNOWN UINT64_MAX

typedef enum ae_result {
    AE_OK = 0,
    AE_END = 1,              // nothing left to read
    AE_ERR_ARGUMENT = -1,
    AE_ERR_MEMORY = -2,
    AE_ERR_IO = -3,          // the file could not be opened or read
    AE_ERR_FORMAT = -4,      // not a format this build knows
    AE_ERR_CORRUPT = -5,     // a known format, too damaged to open
    AE_ERR_LIMIT = -6,       // beyond the limits above, even if the file is valid
    AE_ERR_UNSUPPORTED = -7, // a known format, in a variant that is not supported
    AE_ERR_DEVICE = -8,
    AE_ERR_BUSY = -9,
    AE_ERR_STOPPED = -10     // ae_source_interrupt was called
} ae_result;
AE_API const char *ae_result_text(ae_result result);

// Sample formats, always interleaved, little-endian. AE_S24 takes 3 bytes. Floats are -1 to 1.
typedef enum ae_format { AE_FORMAT_NONE = 0, AE_S16, AE_S24, AE_S32, AE_F32, AE_F64 } ae_format;
AE_API size_t ae_format_size(ae_format format); // bytes per sample

typedef enum ae_codec {
    AE_CODEC_PCM = 1, AE_CODEC_FLAC, AE_CODEC_MP3, AE_CODEC_OPUS, AE_CODEC_VORBIS, AE_CODEC_WAVPACK, AE_CODEC_ALAC,
    AE_CODEC_EXTERNAL, AE_CODEC_AAC, AE_CODEC_DSD
} ae_codec;

typedef struct ae_info {
    ae_codec codec;
    uint32_t rate;
    uint32_t channels;
    uint32_t bits;       // meaningful bits per sample; 0 for lossy codecs, which have none
    int is_float;        // samples are floating point
    int lossless;
    uint64_t frames;     // length, one frame being one sample of every channel; AE_UNKNOWN if the file does not say
    int frames_exact;    // 0 when the length is an estimate (some MP3 files)
    ae_format native;    // the narrowest format that holds every sample exactly
} ae_info;

// ---------------------------------------------------------------------------------------------------------------
// Sources

typedef struct ae_source ae_source;

// Your own storage: an archive or a network cache, for example. read copies up to size bytes from offset and returns
// how many, 0 at the end, or a negative number on error. A short count is not an error. read is called from one thread
// at a time.
typedef struct ae_io {
    void *user;
    int64_t (*read)(void *user, uint64_t offset, void *buffer, size_t size);
    uint64_t size;             // AE_UNKNOWN if not known
    void (*close)(void *user); // may be NULL; called once, also when opening fails
    // May be NULL. For storage whose read may wait, such as a network. It is called from another thread, with 1 when
    // nobody wants the answer any more: a waiting read then returns an error at once, and so do later ones, until it is
    // called with 0. It must return quickly and must not call this library.
    void (*interrupt)(void *user, int on);
} ae_io;

AE_API ae_result ae_source_open_path(const char *path, ae_source **out);
AE_API ae_result ae_source_open_io(const ae_io *io, ae_source **out);
// The bytes must stay valid until the source is closed.
AE_API ae_result ae_source_open_memory(const void *bytes, size_t size, ae_source **out);
AE_API void ae_source_close(ae_source *source);

AE_API void ae_source_info(const ae_source *source, ae_info *out);
// Reads up to `frames` frames. Returns AE_OK with *got > 0, AE_END with *got == 0, or an error. A format at least as
// wide as info.native gives the exact samples; a narrower one rounds to nearest, without dither.
AE_API ae_result ae_source_read(ae_source *source, void *out, size_t frames, ae_format format, size_t *got);
// The unconverted DSD of a DSF or DFF file: each byte holds 8 bits of one channel, the oldest on top, and the channels
// take turns. A frame is the same as above, one byte of each channel, so positions, lengths and seeks are shared with
// ae_source_read, and the two can be mixed.
// ae_source_has_dsd returns 0 if this is not possible: the file has no DSD, is incomplete, or its size is not known.
AE_API int ae_source_has_dsd(const ae_source *source);
AE_API ae_result ae_source_read_dsd(ae_source *source, uint8_t *out, size_t frames, size_t *got);
AE_API ae_result ae_source_seek(ae_source *source, uint64_t frame);
AE_API uint64_t ae_source_position(const ae_source *source);
// How many frames were replaced by silence so far because the file is damaged there.
AE_API uint64_t ae_source_damaged_frames(const ae_source *source);
// From any thread, while the source is open. With 1, a read, seek or measurement in progress gives up with
// AE_ERR_STOPPED, and so does every later one until this is called with 0. The position is lost: seek before reading
// on.
AE_API void ae_source_interrupt(ae_source *source, int on);
// Reads the whole source and measures it as EBU R128 does. lufs is -HUGE_VAL for silence. peak is the largest sample.
// The source is back at its start afterwards. This takes a while; ae_source_interrupt ends it early. rest, if not NULL, is
// called after each second of sound and may sleep.
AE_API ae_result ae_source_loudness(ae_source *source, double *lufs, double *peak, void (*rest)(void *user), void *user);

// ---------------------------------------------------------------------------------------------------------------
// Player

typedef struct ae_player ae_player;

typedef struct ae_player_config {
    ae_format format;      // what ae_player_render writes
    uint32_t rate;         // 0: follow each track, which untouched output needs
    uint32_t channels;     // 0: follow each track
    double buffer_seconds; // decoded ahead. 0: the default of 10 s, or as much as fits in 16 MB. More lets the processor sleep longer
    int manual;            // 1: no thread is created, and you call ae_player_pump (web, tests)
    // May be NULL. Something new has happened: call ae_player_poll_event and ae_device_poll_event until they have
    // nothing left. This makes regular polling unnecessary. It is called without a lock from the decoding thread, or
    // inside ae_player_pump, never from the real-time thread. It may call everything except ae_player_destroy and
    // ae_device_close.
    void (*changed)(void *user);
    void *user;
} ae_player_config;

typedef struct ae_track {
    uint64_t id;    // yours; events and the state give it back
    double gain_db; // applied to this track for equal loudness; 0 leaves the samples untouched
    double peak;    // its largest sample, 1 being full scale. The gain is lowered so that the peak stays below full scale. 0: not known
} ae_track;

AE_API ae_result ae_player_create(const ae_player_config *config, ae_player **out);
AE_API void ae_player_destroy(ae_player *player); // stop its device first

// These calls take over the source, and the player closes it, even if they fail. They return at once: ae_source_open_*
// has already reported errors in opening, and errors in reading come as events.
// ae_player_set_current with NULL drops the current and the next track: the sound fades out into silence. There is no
// AE_EVENT_ENDED for that, the player stays playing or paused as it was, and the call is never refused. Without it, the
// last source stays open after its end, so that a seek can go back into it.
// The decoding thread (or the next ae_player_pump) closes the sources a moment after the call, as soon as a read in
// progress gives up: see ae_io.interrupt. All are closed once ae_player_get_state gives rate 0;
// ae_player_config.changed is called then.
AE_API ae_result ae_player_set_current(ae_player *player, ae_source *source, const ae_track *track);
AE_API ae_result ae_player_set_next(ae_player *player, ae_source *source, const ae_track *track); // NULL: none
AE_API ae_result ae_player_seek(ae_player *player, uint64_t frame); // in frames of the current track
// Changes the gain of a track that was handed over before, even while it plays.
AE_API ae_result ae_player_set_gain(ae_player *player, const ae_track *track);
AE_API void ae_player_play(ae_player *player);
AE_API void ae_player_pause(ae_player *player);
AE_API void ae_player_set_volume(ae_player *player, double gain); // 0 to 1; 1 leaves the samples untouched
AE_API ae_result ae_player_set_crossfade(ae_player *player, double seconds); // 0: gapless
#define AE_EQ_BANDS 10 // centred on 31.25, 62.5, 125 ... 16000 Hz
AE_API ae_result ae_player_set_equaliser(ae_player *player, const double *gains_db); // AE_EQ_BANDS gains, NULL: off

typedef struct ae_player_state {
    int playing;
    int ended;          // everything handed over has been heard
    int waiting;        // playing, but no sound comes because the source is slow
    uint64_t track;     // the track being heard. It and the next three are 0 when nothing is loaded
    uint64_t position;  // in frames of the track: what leaves the speaker now, as far as the system reports its delay
    uint64_t frames;    // length of the track
    uint32_t rate;      // rate of the track
    uint64_t underrun_frames;
    double latency;     // seconds from ae_player_render to the speaker
    double ready;       // seconds of decoded music left; if no more arrives, the player waits after that. Below 0: the rest is all decoded
} ae_player_state;
AE_API void ae_player_get_state(ae_player *player, ae_player_state *out);

typedef enum ae_event_type {
    AE_EVENT_TRACK_STARTED = 1, // it is heard, not merely decoded
    AE_EVENT_ENDED,
    AE_EVENT_ERROR,             // result says why; playback goes on with the next track
    AE_EVENT_DAMAGED            // part of the track was replaced by silence
} ae_event_type;
typedef struct ae_event { ae_event_type type; uint64_t track; ae_result result; } ae_event;
AE_API int ae_player_poll_event(ae_player *player, ae_event *out); // 1 if there was one

// Why the output is not the file's own samples. 0 means bit-perfect.
enum {
    AE_WHY_NOTHING_PLAYING = 1 << 0,
    AE_WHY_LOSSY_SOURCE = 1 << 1,      // the file itself is lossy: there is no original to match
    AE_WHY_RESAMPLED = 1 << 2,
    AE_WHY_CHANNELS = 1 << 3,
    AE_WHY_NARROW_FORMAT = 1 << 4,     // fewer bits than the file has
    AE_WHY_VOLUME = 1 << 5,
    AE_WHY_TRACK_GAIN = 1 << 6,
    AE_WHY_EQUALISER = 1 << 7,
    AE_WHY_CROSSFADE = 1 << 8,
    AE_WHY_NO_DEVICE = 1 << 9,         // you read the samples yourself, so what happens next is not known here
    AE_WHY_SHARED_DEVICE = 1 << 10,    // the system's mixer comes after the player
    AE_WHY_DAMAGED = 1 << 11,
    AE_WHY_UNDERRUN = 1 << 12,
    // Only for DSD that is converted to PCM. The other bits then give the reason, including VOLUME, TRACK_GAIN,
    // EQUALISER and CROSSFADE, which are set whenever that setting is on. If this bit is alone, DoP is not allowed on
    // this device.
    AE_WHY_DSD_CONVERTED = 1 << 13,
    // The card did not open for DoP: not direct, not ALSA, not this rate or number of channels, or fewer than 24 real
    // bits.
    AE_WHY_DSD_REFUSED = 1 << 14,
    AE_WHY_DSD_FILE = 1 << 15     // the file does not give its DSD: see ae_source_has_dsd
};
typedef struct ae_output {
    int bit_perfect;    // why == 0
    int untouched;      // this library did not process the samples, whatever came before (a lossy file) or comes after (a mixer)
    uint32_t why;
    ae_info source;
    uint32_t rate, channels;
    ae_format format;
    // What the sound card was opened with, as the system reports it; 0 without a card. exclusive: no mixer in between.
    uint32_t device_rate, device_channels;
    int exclusive;
    ae_format device_format;
    int dop;            // the card gets the DSD of the file, packed as DoP: 16 DSD bits in each frame. rate and format describe these frames
} ae_output;
AE_API void ae_player_get_output(ae_player *player, ae_output *out);

// The output side. ae_player_render is made for a real-time thread: it never allocates, locks, waits, logs or makes a
// system call. It fills `frames` frames and returns how many are music; the rest is silence.
AE_API size_t ae_player_render(ae_player *player, void *out, size_t frames);
// When the output follows the tracks, its format can change, and it is not known before the first track.
// ae_player_render then gives silence, and this returns 1. Call ae_player_accept_format from the thread that renders,
// or while none does, and reopen the device with the rate and channels it returns. AE_ERR_BUSY: the change is no longer
// needed, go on rendering.
AE_API int ae_player_format_changed(ae_player *player, uint32_t *rate, uint32_t *channels);
AE_API ae_result ae_player_accept_format(ae_player *player, uint32_t *rate, uint32_t *channels);
AE_API int ae_player_pump(ae_player *player); // manual mode: decodes ahead. 0 when there is nothing to do for now
// Manual mode, after ae_player_pump: seconds until that has work again. Below 0: only after another call.
AE_API double ae_player_idle(ae_player *player);
// For those who call ae_player_render themselves, from the same thread: in how many seconds the last frames it gave
// will be heard.
AE_API void ae_player_set_latency(ae_player *player, double seconds);

// ---------------------------------------------------------------------------------------------------------------
// Devices

typedef struct ae_device ae_device;
typedef enum ae_backend {
    AE_BACKEND_NULL = 1, // keeps time like a sound card and discards the samples
    AE_BACKEND_FILE,     // raw samples to a new file, as fast as they come; stops at the end of the queue
    AE_BACKEND_ALSA,     // Linux: ALSA only; the name is that of an ALSA device
    AE_BACKEND_SYSTEM    // the sound system: PulseAudio or PipeWire, ALSA, AAudio, OpenSL, Core Audio, WASAPI, Web Audio
} ae_backend;
typedef struct ae_device_config {
    ae_backend backend;
    const char *name;    // the device, as the system names it; NULL: the default. For a file: its path, which must not exist yet
    int direct;          // no mixer and no conversion by the system, or an error. Possible with ALSA (a hw: device) and WASAPI
    double latency;      // seconds between render and the speaker; 0 for the default
    // The app has told the system's mixer to pass samples on unchanged: on Android 14, setPreferredMixerAttributes with
    // MIXER_BEHAVIOR_BIT_PERFECT. This is trusted as long as the device runs at the rate and channels of the track.
    int exact_mixer;
    // Sends DSD to the card unconverted, as DoP 1.1. Set it only if the user confirms that the converter knows DoP: no
    // system can tell, and a converter that does not plays quiet noise instead of music, with a strong tone above
    // hearing. It needs direct, and ALSA.
    // DoP is used when the volume is 1, the track has no gain, equaliser and crossfade are off, and the card opens with
    // exactly 1/16 of the DSD rate, the channels of the file and 24 bits. Otherwise the DSD is converted, and
    // ae_output.why says so. When one of these conditions changes, the card is reopened and the track goes on where it
    // was.
    // While the card is open for DoP it gets nothing but DoP: DSD silence in a pause and between tracks. After a pause
    // of 10 s it is closed.
    int dop;
    // The card for which dop is allowed: the ae_output_info.about saved when the user allowed it. Another card under
    // the same name gets PCM. NULL: the card that is there when this device is opened. A card that cannot be identified
    // gets PCM. On HDMI the names of the screens are part of the identity, and without a screen name there is no DoP.
    // On an optical or coaxial output nothing is known about what is plugged in, so another converter there gets DoP
    // too.
    const char *dop_card;
    const char *app_name; // shown in the system's volume control; NULL: "Sotto"
} ae_device_config;
typedef enum ae_device_event {
    AE_DEVICE_NOTHING,
    // Unplugged. The player is paused where it was. Playing again opens the same device again. If it is not there,
    // ae_device_finished returns 1, and the app decides which device to use instead.
    AE_DEVICE_LOST,
    AE_DEVICE_CHANGED,     // the sound now goes to another device, without stopping
    AE_DEVICE_INTERRUPTED, // by a phone call, for example. The player is paused
    AE_DEVICE_AVAILABLE    // the interruption is over: the app may play again
} ae_device_event;
AE_API ae_device_event ae_device_poll_event(ae_device *device); // the oldest event not read yet
AE_API ae_result ae_device_open(ae_player *player, const ae_device_config *config, ae_device **out);
// Fades out what plays, and returns when that has left the speaker: after about two and a half times the latency asked
// for. Measured on PipeWire with 0.06 s: 143 ms on average, 160 at most; while resting (see ae_device_rest), 0.7 to
// 0.83 s. Returns at once when nothing plays.
AE_API void ae_device_close(ae_device *device);
// 1: the screen is off. The device takes more sound at once, so that the processor sleeps longer; pausing and volume
// changes are heard up to half a second later. Where the system can (PulseAudio, PipeWire), this changes during
// playback without a gap; elsewhere, when the device is opened next.
AE_API void ae_device_rest(ae_device *device, int on);
AE_API int ae_device_finished(ae_device *device); // 1 if it stopped by itself: at the end of the queue for a file, or because of an error
AE_API ae_result ae_device_error(ae_device *device);

// The outputs there are now. This asks the system, which can take some 10 ms: do not call it while drawing.
typedef struct ae_outputs ae_outputs;
typedef struct ae_output_info {
    char id[256];        // for ae_device_config.name. Stays the same from day to day, where the system has such an id
    char name[256];      // for display
    int is_default;
    int can_direct;      // ae_device_config.direct works, unless another program holds the device
    ae_backend backend;  // to open it with
    uint32_t rate, bits; // the best it reports; 0: not known
    // Only on Linux and with can_direct: maker, model and port as the driver reports them, for HDMI also the screens.
    // "": not known.
    char about[256];
} ae_output_info;
// changed: may be NULL. Called from a thread of the library when an output came, went or became the default. It must
// not call ae_outputs_close.
AE_API ae_result ae_outputs_open(void (*changed)(void *user), void *user, ae_outputs **out);
AE_API void ae_outputs_close(ae_outputs *outputs);
// count: how many outputs there are, even if that is more than room.
AE_API ae_result ae_outputs_list(ae_outputs *outputs, ae_output_info *list, uint32_t room, uint32_t *count);

// ---------------------------------------------------------------------------------------------------------------
// Sample rate conversion, also usable alone. 64-bit samples, interleaved.

typedef struct ae_resampler ae_resampler;
AE_API ae_result ae_resampler_create(uint32_t in_rate, uint32_t out_rate, uint32_t channels, ae_resampler **out);
AE_API void ae_resampler_destroy(ae_resampler *resampler);
AE_API void ae_resampler_reset(ae_resampler *resampler);
// Consumes up to *in_frames and writes up to *out_frames; both are set to what was done. in == NULL: the input is over;
// call again until *out_frames comes back 0. The output is aligned with the input, so there is no delay to remove.
AE_API ae_result ae_resampler_process(ae_resampler *resampler, const double *in, size_t *in_frames, double *out, size_t *out_frames);

#ifdef __cplusplus
}
#endif
#endif
