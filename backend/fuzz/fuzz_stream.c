// libFuzzer: reads, seeks, downloads, broken answers, changed files, a full disk and power failures, all chosen by the
// input. See tests/stream_sim.h.
#include "../tests/stream_sim.h"
int LLVMFuzzerTestOneInput(const u8 *data, size_t size);
int LLVMFuzzerTestOneInput(const u8 *data, size_t size) { sim_run(data, size); return 0; }
