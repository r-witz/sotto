// Checks that two builds of the audio engine decode the same samples.
// usage: samples write DIR FILE...   writes the samples of each file to DIR as 32-bit floats
//        samples check DIR FILE...   compares each file with them; the exit code is 1 if one differs by more than rounding
#include "../src/audio.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    static float x[4096 * AE_MAX_CHANNELS], y[4096 * AE_MAX_CHANNELS];
    int same = 0, near = 0, bad = 0, refused = 0, check = argc > 1 && !strcmp(argv[1], "check");
    double worst = 0;
    for (int i = 3; i < argc; i++) {
        char path[4096];
        const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        snprintf(path, sizeof path, "%s/%s.f32", argv[2], name);
        FILE *f = fopen(path, check ? "rb" : "wb");
        if (!f) { printf("%s: cannot open\n", path); return 1; }
        ae_source *s = NULL;
        ae_info info = {0};
        size_t got, all = 0;
        double most = 0;
        int differ = 0;
        ae_result r = ae_source_open_path(argv[i], &s);
        if (r == AE_OK) ae_source_info(s, &info); else refused++;
        while (r == AE_OK && (r = ae_source_read(s, x, 4096, AE_F32, &got)) == AE_OK) {
            size_t n = got * info.channels;
            all += n;
            if (!check) { fwrite(x, sizeof *x, n, f); continue; }
            if (fread(y, sizeof *y, n, f) != n) { differ = 2; break; }
            if (!memcmp(x, y, n * sizeof *x)) continue;
            differ |= 1;
            for (size_t j = 0; j < n; j++) if (!(fabs((double)x[j] - y[j]) <= most)) most = fabs((double)x[j] - y[j]);
        }
        if (check && fgetc(f) != EOF) differ = 2;
        fclose(f);
        ae_source_close(s);
        if (!check) continue;
        if (differ == 2) { printf("%s: another length (%zu samples here)\n", name, all); bad++; }
        else if (!(most <= 1e-3) || (differ && info.lossless)) { printf("%s: differs by %g\n", name, most); bad++; }
        else if (differ) { near++; if (most > 1e-5) printf("%s: differs by %g\n", name, most); }
        else same++;
        if (most > worst) worst = most;
    }
    if (check) printf("%d files the same, %d within %g, %d wrong; %d are refused\n", same, near, worst, bad, refused);
    return bad != 0;
}
