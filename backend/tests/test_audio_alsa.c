// Tests the ALSA output with ALSA's own silent "null" device and with a sound card that is a file. ALSA gets a
// configuration of its own, so no real card is opened. These devices have no clock and take everything at once, so the
// "frames late" that the test prints mean nothing.
// usage: test_alsa FILE WORK_DIR
#include "../src/audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Every output that the list calls direct can be opened in direct mode, and then plays without a mixer.
static int direct(const char *path) {
    ae_outputs *o;
    ae_output_info list[64];
    uint32_t n = 0, found = 0, bad = 0;
    ae_result r = ae_outputs_open(NULL, NULL, &o);
    if (r == AE_OK) { r = ae_outputs_list(o, list, 64, &n); ae_outputs_close(o); }
    if (r != AE_OK) { printf("no list of the outputs: %s\n", ae_result_text(r)); return 1; }
    for (uint32_t i = 0; i < n && i < 64; i++) {
        if (!list[i].can_direct) continue;
        ae_player *p;
        ae_device *d;
        ae_source *s;
        if (ae_player_create(&(ae_player_config){.format = AE_F32}, &p) || ae_source_open_path(path, &s)) return 1;
        ae_player_set_current(p, s, &(ae_track){.id = 7});
        ae_player_play(p);
        r = ae_device_open(p, &(ae_device_config){.backend = list[i].backend, .name = list[i].id, .direct = 1}, &d);
        ae_output now = {0};
        for (int k = 0; k < 300 && r == AE_OK && !now.device_rate; k++) { usleep(10000); ae_player_get_output(p, &now); }
        if (r != AE_OK || !now.exclusive || (now.why & (AE_WHY_NO_DEVICE | AE_WHY_SHARED_DEVICE)) || !list[i].name[0] || list[i].rate < 44100
            || list[i].bits < 24) {
            printf("%s (%s), %u Hz, %u bits: %s, exclusive %d, why 0x%x\n", list[i].id, list[i].name, list[i].rate, list[i].bits, ae_result_text(r),
                now.exclusive, now.why);
            bad = 1;
        }
        found++;
        if (r == AE_OK) ae_device_close(d);
        ae_player_destroy(p);
    }
    printf("%u outputs, %u direct\n", n, found);
    return bad || !found;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    char conf[4200];
    snprintf(conf, sizeof conf, "%s/asound.conf", argv[2]);
    FILE *f = fopen(conf, "w");
    if (!f) return 1;
    fprintf(f, "pcm.null { type null }\nctl.hw { @args [ CARD ] @args.CARD { type string } type hw card $CARD }\n"
        "pcm.hw { @args [ CARD DEV ] @args.CARD { type string } @args.DEV { type integer default 0 }\n"
        "type file file \"%s/card.raw\" format raw slave.pcm { type null } hint { show on description \"A card that is a file\" } }\n"
        "pcm.dmix { @args [ CARD DEV ] @args.CARD { type string } @args.DEV { type integer default 0 } type null }\n"
        "pcm.\"hw:0,0\" { type null hint { show on description \"A card that is a file\" } }\n", argv[2]);
    fclose(f);
    setenv("ALSA_CONFIG_PATH", conf, 1);
    int bad = 0;
    static const ae_format formats[] = {AE_S16, AE_S24, AE_S32, AE_F32};
    for (int k = 0; k < 4; k++) {
        ae_player *p;
        ae_device *d;
        ae_source *s;
        if (ae_player_create(&(ae_player_config){.format = formats[k]}, &p) || ae_source_open_path(argv[1], &s)) return 1;
        ae_player_set_current(p, s, &(ae_track){.id = 7});
        ae_player_play(p);
        ae_result r = ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_ALSA, .name = "null"}, &d);
        if (r) { printf("format %d: cannot open: %s\n", formats[k], ae_result_text(r)); bad = 1; ae_player_destroy(p); continue; }
        ae_player_state st = {0};
        for (int i = 0; i < 3000 && !st.ended && !ae_device_finished(d); i++) { usleep(10000); ae_player_get_state(p, &st); }
        ae_output o;
        ae_player_get_output(p, &o);
        printf("format %d: ended %d, position %llu of %llu, device: %s, why 0x%x, frames late %llu\n", formats[k], st.ended, (unsigned long long)st.position,
            (unsigned long long)st.frames,
               ae_result_text(ae_device_error(d)), o.why, (unsigned long long)st.underrun_frames);
        bad |= !st.ended;
        ae_device_close(d);
        ae_player_destroy(p);
    }
    // Direct mode accepts only real hardware.
    ae_player *p;
    ae_device *d;
    ae_player_create(&(ae_player_config){.format = AE_S16}, &p);
    if (ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_ALSA, .name = "null", .direct = 1}, &d) != AE_ERR_ARGUMENT) {
        printf("direct mode took a device that is not hw:\n");
        bad = 1;
    }
    ae_player_destroy(p);
    return bad | direct(argv[1]);
}
