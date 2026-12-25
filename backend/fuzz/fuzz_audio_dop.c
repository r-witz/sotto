// libFuzzer: the input is a list of calls on a player in manual mode, with a card that is opened for DoP or for PCM as
// the player requests. Every byte that a card opened for DoP receives must be the right one of the right track, or DSD
// silence. Nothing may be lost or come twice. Music that has to be changed on its way must never arrive as DoP: at
// another volume, with an equaliser, a gain or a crossfade, or while paused.
#include "../src/audio_in.h"
#include "../tests/audio_dsd.h"
#include <math.h>
#include <stdio.h>

static const uint8_t *in_p, *in_end;
static bool talk;
#define SAY(...) do { if (talk) printf(__VA_ARGS__); } while (0)
#define MUST(c, ...) do { if (!(c)) { \
    fprintf(stderr, "broken promise, line %d: %s: ", __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); abort(); } } while (0)
static unsigned byte(void) { return in_p < in_end ? *in_p++ : 0; }

enum { MOST = 4096 };
static struct { uint32_t frames, rate, channels; bool dsd; double gain; } files[1024]; // by id
static uint8_t *kept[1024];
static unsigned made;

static ae_source *make(void) {
    unsigned shape = byte(), size = byte(), id = ++made;
    uint32_t frames = (shape & 8 ? size : size * 97) + 1, ch = shape & 4 ? 1 : 2, rate = (shape & 3) == 3 ? 705600 : 352800;
    bool dsd = (shape & 0x70) != 0x70;
    size_t n;
    ae_source *s = NULL;
    files[id].frames = frames; files[id].rate = rate; files[id].channels = ch; files[id].dsd = dsd; files[id].gain = 1;
    if (dsd) kept[id] = dsd_file(shape >> 4 & 3 ? 2 : 0, id, rate * 8, ch, frames, &n);
    else {
        n = 44 + frames * ch * 2;
        uint8_t *p = kept[id] = calloc(1, n);
        p = dsd_text(p, "RIFF"); p = dsd_put(p, n - 8, 4, false); p = dsd_text(p, "WAVEfmt "); p = dsd_put(p, 16, 4, false); p = dsd_put(p, 1, 2, false);
        p = dsd_put(p, ch, 2, false); p = dsd_put(p, rate, 4, false); p = dsd_put(p, rate * ch * 2, 4, false); p = dsd_put(p, ch * 2, 2, false);
        p = dsd_put(p, 16, 2, false); p = dsd_text(p, "data"); p = dsd_put(p, frames * ch * 2, 4, false);
        memset(p, 0x11, frames * ch * 2);
    }
    ae_result r = ae_source_open_memory(kept[id], n, &s);
    MUST(r == AE_OK || (!dsd && frames < 64), "open: %s", ae_result_text(r));
    MUST(!s || ae_source_has_dsd(s) == dsd, "DSD of a file");
    SAY("%u: %s, %u frames, %u Hz, %u channels\n", id, dsd ? "DSD" : "PCM", frames, rate, ch);
    return s;
}

// The card
static bool open, dop, refuses;
static uint32_t channels;
static uint8_t mark, last_mark;
static bool follow(ae_player *p) { // does what card_follow in audio_device.c does
    uint32_t rate, ch, r2, c2;
    if (!ae_player_format_changed(p, &rate, &ch)) return false;
    ae_result r;
    if (ae_player_wants_dop(p, true, &r2, &c2) && refuses) ae_player_dop_refused(p, r2, c2);
    else if (ae_player_wants_dop(p, true, &r2, &c2)) {
        r = ae_player_accept_as(p, r2, c2, r2, c2, true);
        MUST(r == AE_OK, "%s", ae_result_text(r));
        open = dop = true; channels = c2;
        SAY("card open for DoP: %u Hz, %u channels\n", r2, c2);
        return true;
    }
    r = ae_player_accept_as(p, rate, ch, rate, ch, false);
    MUST(r == AE_OK, "%s", ae_result_text(r));
    open = true; dop = false; channels = ch;
    SAY("card open for PCM: %u Hz, %u channels\n", rate, ch);
    return true;
}

// Checks that these n frames end where the state says playback is. Playback may have begun within them. A byte of
// another track can match by chance.
static bool as_told(const uint8_t *x, size_t n, const ae_player_state *st) {
    if (st->position < 1) return false;
    for (size_t i = st->position < n ? (n - (size_t)st->position) * channels : 0; i < n * channels; i++)
        if (x[i] != dsd_byte((unsigned)st->track, i % channels, (size_t)st->position + i / channels - n)) return false;
    return true;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((talk = getenv("TALK") != NULL)) setvbuf(stdout, NULL, _IONBF, 0);
    in_p = data; in_end = data + size;
    made = 0;
    open = dop = refuses = false;
    mark = 0x05; last_mark = 0;
    static uint8_t dsd[MOST * 2 + 2], out[MOST * 4];
    static double pcm[(MOST + 1) * 2];
    ae_player *p = NULL;
    ae_player_create(&(ae_player_config){.format = AE_F64, .manual = 1, .buffer_seconds = byte() & 1 ? 0.05 : 0.2}, &p);
    ae_dop allowed = AE_DOP_ON;
    ae_player_dop(p, allowed);
    double volume = 1, crossfade = 0;
    // asked: a request that has not been seen yet, so the old playback goes on
    bool equal = false, playing = false, any = false, jumped = true, asked = true, far = false;
    unsigned track = 0;
    uint32_t frame = 0; // the last one that was heard
    for (int step = 0; step < 400 && in_p < in_end && made < 1000; step++) {
        unsigned op = byte();
        ae_source *s;
        switch (op % 16) {
            case 0: if ((s = make())) { ae_player_set_current(p, s, &(ae_track){.id = made}); jumped = asked = true; } break;
            case 1: case 2: if ((s = make())) ae_player_set_next(p, s, &(ae_track){.id = made}); break;
            case 3: if (op & 16) ae_player_set_next(p, NULL, NULL); break;
            case 4: { unsigned to = byte() * 97u + (op >> 4); ae_player_seek(p, to); jumped = asked = true; SAY("seek %u\n", to); break; }
            case 5: ae_player_play(p); playing = true; SAY("play\n"); break;
            case 6: ae_player_pause(p); playing = false; SAY("pause\n"); break;
            case 7: volume = op & 16 ? 1 : 0.999 - byte() / 256.0; ae_player_set_volume(p, volume); asked = true; SAY("volume %g\n", volume); break;
            case 8: crossfade = op & 16 ? 0 : byte() / 4096.0; ae_player_set_crossfade(p, crossfade); asked = true; SAY("crossfade %g\n", crossfade); break;
            case 9: equal = !(op & 16); ae_player_set_equaliser(p, (double[AE_EQ_BANDS]){equal ? 2 : 0}); asked = true; SAY("equaliser %d\n", equal); break;
            case 10: if (made) {
                unsigned id = made - byte() % (made < 4 ? made : 4);
                files[id].gain = op & 16 ? 0 : -1;
                ae_player_set_gain(p, &(ae_track){.id = id, .gain_db = files[id].gain});
                asked = true;
                SAY("gain %g of %u\n", files[id].gain, id);
                files[id].gain = files[id].gain == 0;
            } break;
            case 11: if (op & 16) { refuses = op & 32; SAY("refuses %d\n", refuses); }
                else { allowed = (ae_dop)(byte() % 3); ae_player_dop(p, allowed); asked = true; SAY("DoP %d\n", (int)allowed); } break;
            case 12: if (open) { ae_player_set_latency(p, op & 32 ? 0 : byte() / 1024.0); far = true; SAY("latency\n"); } break;
            case 13: { int n = 1 + (int)byte() % 8; while (n-- && ae_player_pump(p)) {} SAY("pump\n"); break; }
            default: {
                if (op & 16) { while (ae_player_pump(p)) {} asked = false; }
                if (op & 32) while (follow(p)) { while (ae_player_pump(p)) {} asked = false; }
                if (!open) break;
                size_t n = op & 64 ? byte() * 16u + 1 : byte() % 32 + 1u;
                ae_output o0, o1;
                ae_player_state st;
                ae_player_get_output(p, &o0);
                memset(dsd, 0x7E, sizeof dsd);
                for (size_t i = 0; i < (n + 1) * 2; i++) pcm[i] = 7;
                size_t got = dop ? ae_player_render_dsd(p, dsd, n / 2 * 2, channels) : ae_player_render(p, pcm, n);
                ae_player_get_output(p, &o1);
                ae_player_get_state(p, &st);
                SAY("render %zu: %zu, track %d at %d, why %x\n", n, got, (int)st.track, (int)st.position, o1.why);
                if (!dop) {
                    for (size_t i = 0; i < n * channels; i++) MUST(fabs(pcm[i]) < 4, "sample %g", pcm[i]);
                    MUST(pcm[n * channels] == 7, "written behind the end");
                    bool wanted = volume != 1 || equal || crossfade > 0 || allowed != AE_DOP_ON;
                    MUST(asked || far || wanted || ae_player_format_changed(p, NULL, NULL) || !(o1.why & AE_WHY_DSD_CONVERTED)
                        || (o1.why & (AE_WHY_DSD_REFUSED | AE_WHY_TRACK_GAIN | AE_WHY_NOTHING_PLAYING)), "converted without a reason: %x", o1.why);
                    if (got) any = false;
                    break;
                }
                n = n / 2 * 2;
                ae_dop_pack(dsd, n / 2, channels, AE_DOP_24, &mark, out);
                for (size_t i = 0; i < n / 2 * channels; i++) {
                    uint8_t m = out[i * 3 + 2];
                    if (i % channels == 0) { MUST((m == 0x05 || m == 0xFA) && m != last_mark, "mark %02x after %02x", m, last_mark); last_mark = m; }
                    MUST(m == last_mark, "the marks of one frame differ");
                    const uint8_t *first = dsd + i / channels * 2 * channels + i % channels; // the older byte, in the higher place
                    MUST(out[i * 3 + 1] == first[0] && out[i * 3] == first[channels], "packing");
                }
                MUST(dsd[n * channels] == 0x7E, "written behind the end");
                for (size_t i = got * channels; i < n * channels; i++) MUST(dsd[i] == 0x69, "%02x in the silence", dsd[i]);
                if (!got) break;
                MUST(playing && volume == 1 && !equal, "DSD where there must be silence");
                MUST(asked || (crossfade <= 0 && allowed == AE_DOP_ON), "DSD that should be converted");
                for (size_t i = 0; i < got; i++) {
                    const uint8_t *x = dsd + i * channels;
                    if (any && (!jumped || (!far && frame + 1 < files[track].frames && x[0] == dsd_byte(track, 0, frame + 1) && !as_told(x, got - i, &st)))) {
                        // Which of the next tracks was not withdrawn is unknown here, but its bytes identify it.
                        if (++frame == files[track].frames) {
                            frame = 0;
                            do track++; while (track <= made && !(files[track].dsd && x[0] == dsd_byte(track, 0, 0)
                                && (i + 1 >= got || files[track].frames < 2 || x[channels] == dsd_byte(track, 0, 1))));
                            MUST(track <= made, "after a track comes %02x", x[0]);
                        }
                    } else { // at an unknown place: the state says where this rendering ended
                        if (far || asked || (uint32_t)st.position < got - i) { any = false; i = got; break; }
                        track = (unsigned)st.track; frame = (uint32_t)(st.position - (got - i)); any = true; jumped = false;
                    }
                    for (uint32_t c = 0; c < channels; c++) MUST(x[c] == dsd_byte(track, c, frame), "track %u, frame %u: %02x", track, frame, x[c]);
                }
                if (asked) jumped = true;
                if (!any) break;
                MUST(asked || far || (st.track == track && st.position == frame + 1),
                    "heard frame %u of track %u, told %d of %d", frame, track, (int)st.position, (int)st.track);
                MUST(asked || files[track].gain == 1, "a track with a gain");
                const uint32_t harmless = AE_WHY_NO_DEVICE | AE_WHY_UNDERRUN | AE_WHY_NOTHING_PLAYING;
                MUST(asked || far || (o1.dop && !(o1.why & ~harmless)), "DoP, but it says %x", o1.why);
                break;
            }
        }
    }
    // Whatever was done before: when playback goes on to the end, it must end and report it.
    ae_player_play(p);
    ae_player_state st = {0};
    for (int k = 0; k < 2000 && !st.ended && made; k++) {
        while (ae_player_pump(p)) {}
        while (follow(p)) while (ae_player_pump(p)) {}
        if (!open) break;
        if (dop) ae_player_render_dsd(p, dsd, MOST, channels); else ae_player_render(p, pcm, MOST);
        if (far) ae_player_set_latency(p, 0);
        ae_player_get_state(p, &st);
    }
    MUST(st.ended || !st.track, "never ends: track %d at %d of %d", (int)st.track, (int)st.position, (int)st.frames);
    ae_player_destroy(p);
    for (unsigned i = 1; i <= made; i++) free(kept[i]);
    return 0;
}
