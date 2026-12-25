// The audio engine alone as a WebAssembly module, for the tests and for pages that need no music library. It wraps the engine in functions that take and
// return only numbers and addresses, because JavaScript knows no structs. See ../../SOUND.md.
#include "../../../../src/audio_in.h"
#include <stdlib.h>
#define JS(name) __attribute__((import_module("ae"), import_name(#name))) js_##name
#define EXPORT(name) __attribute__((export_name(#name))) name

double JS(read)(int file, double at, void *out, double n); // returns the number of bytes read, or a negative number on failure
void JS(close)(int file);

static int64_t file_read(void *u, uint64_t at, void *out, size_t n) { return (int64_t)js_read((int)(intptr_t)u, (double)at, out, (double)n); }
static void file_close(void *u) { js_close((int)(intptr_t)u); }

static double said[16]; // results that JavaScript reads through numbers()
double *EXPORT(numbers)(void) { return said; }

// size is negative when unknown. Returns 0 when the file cannot be opened, and numbers()[0] then has the ae_result.
ae_source *EXPORT(source_open)(int file, double size) {
    ae_source *s = NULL;
    said[0] = ae_source_open_io(&(ae_io){.user = (void *)(intptr_t)file, .read = file_read, .close = file_close, .size = size < 0 ? AE_UNKNOWN : (uint64_t)size}, &s);
    return s;
}
void EXPORT(source_info)(ae_source *s) {
    ae_info i;
    ae_source_info(s, &i);
    said[0] = i.rate;
    said[1] = i.channels;
    said[2] = i.frames == AE_UNKNOWN ? -1 : (double)i.frames;
    said[3] = i.lossless;
}
double EXPORT(source_read)(ae_source *s, void *out, int frames, int format) { // returns the number of frames, 0 at the end, or a negative ae_result
    size_t got = 0;
    ae_result r = ae_source_read(s, out, (size_t)frames, (ae_format)format, &got);
    return r == AE_OK ? (double)got : r == AE_END ? 0 : -(double)r;
}
void EXPORT(source_close)(ae_source *s) { ae_source_close(s); }

ae_player *EXPORT(player_new)(double rate, double channels, double buffer_seconds) {
    ae_player *p = NULL;
    said[0] = ae_player_create(&(ae_player_config){.format = AE_F32, .rate = (uint32_t)rate, .channels = (uint32_t)channels, .buffer_seconds = buffer_seconds, .manual = 1}, &p);
    if (p) ae_player_device_flags(p, AE_WHY_SHARED_DEVICE);
    return p;
}
void EXPORT(player_free)(ae_player *p) { ae_player_destroy(p); }
int EXPORT(player_current)(ae_player *p, ae_source *s, double id) { return ae_player_set_current(p, s, &(ae_track){.id = (uint64_t)id}); }
int EXPORT(player_next)(ae_player *p, ae_source *s, double id) { return ae_player_set_next(p, s, &(ae_track){.id = (uint64_t)id}); }
int EXPORT(player_seek)(ae_player *p, double frame) { return ae_player_seek(p, (uint64_t)frame); }
void EXPORT(player_play)(ae_player *p) { ae_player_play(p); }
void EXPORT(player_pause)(ae_player *p) { ae_player_pause(p); }
void EXPORT(player_volume)(ae_player *p, double gain) { ae_player_set_volume(p, gain); }
void EXPORT(player_state)(ae_player *p) {
    ae_player_state s;
    ae_player_get_state(p, &s);
    const double all[] = {s.playing, s.ended, s.waiting, (double)s.track, (double)s.position, s.rate, (double)s.underrun_frames, s.latency};
    memcpy(said, all, sizeof all);
}

// Decodes ahead for a few milliseconds at most, and then stores four numbers for player.js: in how many seconds to call it again (negative: only after
// another call), what the output has to do (an ae_card_need), and the rate and channels for that.
void EXPORT(player_step)(ae_player *p, int running) {
    uint32_t rate = 0, channels = 0;
    double left;
    for (int i = 0; i < 16 && ae_player_pump(p); i++) {}
    ae_card_need need = ae_player_ask_card(p, running ? AE_CARD_ON : AE_CARD_OFF, &left);
    if (need == AE_CARD_FORMAT && !ae_player_format_changed(p, &rate, &channels)) need = AE_CARD_NOTHING;
    double idle = ae_player_idle(p);
    said[0] = idle < 0 || (left >= 0 && left < idle) ? left : idle;
    said[1] = need;
    said[2] = rate;
    said[3] = channels;
}
// Tells the player that the output is open. The asked values are those of player_step. The output may have opened with others.
int EXPORT(player_accept)(ae_player *p, double asked_rate, double asked_channels, double rate, double channels) {
    return ae_player_accept_as(p, (uint32_t)asked_rate, (uint32_t)asked_channels, (uint32_t)rate, (uint32_t)channels, false);
}

// Called by worklet.js on the audio thread. delay is the time in seconds until the last of these frames is heard.
int EXPORT(player_render)(ae_player *p, float *out, int frames, double delay, double rate) {
    size_t n = ae_player_render(p, out, (size_t)frames);
    if (n == (size_t)frames || ae_player_rang(p)) ae_player_set_latency(p, delay);
    else if (n) ae_player_set_latency(p, delay - (double)((size_t)frames - n) / rate); // silence behind the music must not move its end
    return (int)n;
}
