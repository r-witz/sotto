// Complex Fourier transform of any length made of the factors 2, 3, 5 and 7, in 64-bit arithmetic.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ae_fft ae_fft;
bool ae_fft_length_ok(uint32_t n); // true for multiples of 4 with no prime factor above 7
ae_fft *ae_fft_new(uint32_t n); // NULL if the length is not allowed, is above 2^24, or memory runs out
void ae_fft_free(ae_fft *f);
// Transforms in place. work must hold 2 * n numbers. For the inverse, swap re and im in the call. Nothing is scaled.
void ae_fft_run(const ae_fft *f, double *re, double *im, double *work);
