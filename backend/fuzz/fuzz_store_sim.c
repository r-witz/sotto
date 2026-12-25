// The store on a disk that loses power (tests/store_sim.h). The input chooses what the user does, which calls fail and
// how, when the power is cut, which unsynced writes had reached the disk, and what is damaged at the end.
#include "../tests/store_sim.h"

int LLVMFuzzerTestOneInput(const u8 *data, size_t size);
int LLVMFuzzerTestOneInput(const u8 *data, size_t size) {
    dice d = { .at = data, .end = data + size };
    sim s;
    use *u = calloc(1, sizeof *u);
    sim_init(&s, &d);
    u->ends[0] = true;
    use_next_id = 1;
    sim_trace = getenv("SIM_TRACE") != NULL;
    u32 failure = pick(&d, 256);
    if (failure & 1) {
        s.fail_at = 1 + pick(&d, 128);
        s.fail_end = s.fail_at + (failure & 2 ? 1 + pick(&d, 256) : 1);
        s.failure = failure & 4 ? SOTTO_NO_SPACE : failure & 8 ? SOTTO_NO_MEMORY : SOTTO_BAD_FILE;
    }
    if (failure & 16) s.space = pick(&d, 32768);
    if ((failure & 96) == 96) s.no_folder = 1 + (failure >> 7) * 4;
    if (use_store(&s, u, 200, 1, 2)) while (dice_left(&d)) use_damage(&s, u, &d);
    sim_free(&s);
    free(u);
    return 0;
}
