// libFuzzer: a user and a music server of each kind, with everything that can go wrong between them. See
// tests/server_storm.h.
#include "../tests/server_storm.h"
int LLVMFuzzerTestOneInput(const u8 *data, size_t size);
int LLVMFuzzerTestOneInput(const u8 *data, size_t size) { storm_run(data, size); if (test_failures) abort(); return 0; }
