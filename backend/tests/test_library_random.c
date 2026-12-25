// Runs long random stories on the library and compares each step with the slow model of fuzz_library.c. Also damages
// stored data, as fuzz_library_load.c does. A difference ends the program and prints what differs.
// usage, from the backend folder: test_library_random [STORIES] [SEED]
#define LLVMFuzzerTestOneInput library_damage
#include "../fuzz/fuzz_library_load.c"
#undef LLVMFuzzerTestOneInput
#define LLVMFuzzerTestOneInput library_story
#include "../fuzz/fuzz_library.c"
#undef LLVMFuzzerTestOneInput
#include "test.h"
#include <dirent.h>

static void kept_inputs(const char *folder_) { // inputs that once found a bug; those named "load-" are for damaged data
    DIR *f = opendir(folder_);
    CHECK(f != NULL, "%s", folder_);
    for (struct dirent *e; f && (e = readdir(f));) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        static u8 bytes[1 << 16];
        snprintf(path, sizeof path, "%s/%s", folder_, e->d_name);
        FILE *in = fopen(path, "rb");
        CHECK(in != NULL, "%s", path);
        if (!in) continue;
        size_t size = fread(bytes, 1, sizeof bytes, in);
        fclose(in);
        u8 *copy = memcpy(malloc(size + 1), bytes, size); // an exact allocation, so that a sanitizer sees reads past the end
        (strncmp(e->d_name, "load-", 5) ? library_story : library_damage)(copy, size);
        free(copy);
    }
    if (f) closedir(f);
}

int main(int argc, char **argv) {
    u32 stories = argc > 1 ? (u32)atoi(argv[1]) : 150, seed = argc > 2 ? (u32)atoi(argv[2]) : 1;
    for (u32 i = 0; i < stories; i++) {
        u8 in[1 + 6 * 120];
        u32 steps = 5 + so_mix(seed + i, 1) % 115, size = 1 + steps * 6;
        for (u32 k = 0; k < size; k++) in[k] = (u8)(so_mix(seed + i, k + 2) >> 7);
        // more new files and scans
        for (u32 k = 1; k + 6 <= size; k += 6) if (so_mix(seed + i, k) % 3 == 0) in[k] = (u8)(so_mix(seed + i, k + 9) % 3 ? k % 4 : 14);
        so_import_every = 1 + so_mix(seed + i, 5) % 40;
        const char *keep = getenv("KEEP"); // writes each story to this file before running it, to examine one that fails
        FILE *out = keep ? fopen(keep, "wb") : NULL;
        if (out) { fwrite(in, 1, size, out); fclose(out); }
        library_story(in, size);
        library_damage(in, SO_MIN(size, 300u));
        CHECK(true);
    }
    kept_inputs("tests/crashes/library");
    CHECK(library_steps > stories && library_scans && library_opens && library_refused && load_opens && load_kept);
    printf("%lu steps, %lu scans, %lu times opened, %lu undone, %lu made again without a snapshot; %lu damaged ones opened, %lu with their snapshot\n",
        library_steps, library_scans, library_opens, library_undos, library_refused, load_opens, load_kept);
    printf("not compared after damage: %lu where nobody can tell, %lu that wait for an old name, %lu with other albums in lists\n", library_unclear,
        library_old_names, library_other_albums);
    printf("%lu files with the name, size and date of an older one, %lu that got what a gone one had\n", library_same_dates, library_to_one_that_fits);
    return test_end("library_random");
}
