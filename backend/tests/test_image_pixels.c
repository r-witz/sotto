// Compares the fast pixel loops with the plain ones, on random numbers and on an input that the fuzzer found.
#include "test.h"
#include "../fuzz/fuzz_pixels.c"

int main(void) {
    const u8 out_of_order[] = { 0x23, 0xff, 0x50, 0x00, 0x60 }; // tests/crashes/image_pixels/rows_out_of_order
    LLVMFuzzerTestOneInput(out_of_order, sizeof out_of_order);
    static u8 b[4000];
    for (u32 i = 0; i < 16000; i++) {
        u64 r = 0;
        size_t n = so_hash(&i, 4, 1) % (i % 8 == 4 ? sizeof b : 600) + 1;
        for (size_t k = 0; k < n; k++) { if (!(k & 7)) r = so_hash(&(u64[2]){ i, k }, 16, 2); b[k] = (u8)(r >> (k & 7) * 8); }
        b[0] = (u8)i;
        if (i % 8 == 6) for (u32 k = 2; k < 18; k++) b[k] = k < 5 ? k == 4 : (u8)(b[k] % 3 + (k > 7)); // code lengths that form a valid table
        if (i % 8 == 7) for (size_t k = 2; k < n; k++) b[k] = (u8)(b[k] % (40 + i / 8 % 80));
        LLVMFuzzerTestOneInput(b, n); // aborts when they differ
        CHECK(true);
    }
    return test_end("image_pixels");
}
