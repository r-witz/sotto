// Time to measure the loudness of a file and time to decode it only, with the measured loudness for comparison.
// usage: loudness FILE...
#include "../src/audio.h"
#include "audio_util.h"

int main(int argc, char **argv) {
    for (int k = 1; k < argc; k++) {
        ae_source *s;
        if (ae_source_open_path(argv[k], &s) != AE_OK) { printf("cannot open %s\n", argv[k]); return 1; }
        double lufs = 0, peak = 0, all[5], alone[5];
        ae_info i;
        ae_source_info(s, &i);
        float *x = malloc(2048 * i.channels * sizeof *x);
        for (int r = 0; r < 5; r++) {
            double t = now_s();
            ae_source_loudness(s, &lufs, &peak, NULL, NULL);
            all[r] = now_s() - t;
            size_t got;
            ae_source_seek(s, 0);
            t = now_s();
            while (ae_source_read(s, x, 2048, AE_F32, &got) == AE_OK) {}
            alone[r] = now_s() - t;
        }
        printf("%s: %.10f LUFS, peak %.12f, %.1f ms, decoding alone %.1f ms\n", argv[k], lufs, peak,
            summarise(all, 5).median * 1e3, summarise(alone, 5).median * 1e3);
        free(x);
        ae_source_close(s);
    }
}
