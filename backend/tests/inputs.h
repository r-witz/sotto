// Runs a function on the inputs that once found a bug (tests/crashes/MODULE), and on some random ones that are the same
// each time.
#ifndef INPUTS_H
#define INPUTS_H
#include "test.h"
#include <dirent.h>
#include <stdint.h>
#include <string.h>
static inline void every_input(const char *module, uint32_t by_chance, size_t size, void (*run)(const uint8_t *bytes, size_t size)) {
    static uint8_t bytes[1 << 16];
    char folder[400], path[700];
    unsigned kept = 0;
    snprintf(folder, sizeof folder, "%.*s/crashes/%s", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__, module);
    DIR *d = opendir(folder);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        FILE *f = fopen(path, "rb");
        size_t n = f ? fread(bytes, 1, sizeof bytes, f) : 0;
        if (f) fclose(f);
        run(bytes, n);
        kept++;
    }
    if (d) closedir(d);
    CHECK(kept > 0, "nothing in %s", folder);
    uint64_t x = 1;
    for (uint32_t i = 0; i < by_chance; i++) {
        for (size_t k = 0; k < size; k++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; bytes[k] = (uint8_t)(x >> 24); }
        run(bytes, size);
        CHECK(1);
    }
}
#endif
