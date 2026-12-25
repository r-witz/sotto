// Builds the Fourier transform of audio_fft_pass.h for 64-bit numbers, and picks the AVX2 version at run time where the
// processor has it.
#include "audio_fft.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define REAL double
#define WIDE 4
#include "audio_fft_pass.h"

bool ae_fft_length_ok(uint32_t n) {
    if (!n || n % 4) return false;
    while (n % 2 == 0) n /= 2;
    while (n % 3 == 0) n /= 3;
    while (n % 5 == 0) n /= 5;
    while (n % 7 == 0) n /= 7;
    return n == 1;
}
ae_fft *ae_fft_new(uint32_t n) { return ae_fft_length_ok(n) && n <= 1u << 24 ? (ae_fft *)fft_new(n) : NULL; }
void ae_fft_free(ae_fft *f) { fft_free((fft *)f); }

static void run_plain(const fft *f, double *re, double *im, double *work) { run(f, re, im, work); }
#if defined(__x86_64__)
__attribute__((target("avx2,fma"))) static void run_avx2(const fft *f, double *re, double *im, double *work) { run(f, re, im, work); }
#endif
void ae_fft_run(const ae_fft *f, double *re, double *im, double *work) {
#if defined(__x86_64__)
    if (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) { run_avx2((const fft *)f, re, im, work); return; }
#endif
    run_plain((const fft *)f, re, im, work);
}
