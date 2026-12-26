// Tests host_windows.c, on Windows or with Wine. Build it from backend/:
// zig cc -target x86_64-windows-gnu -std=gnu11 -Ivendor tests/windows_http.c src/host_windows.c src/net.c src/json.c src/text.c
// src/base.c -lwinhttp -lws2_32 -lbcrypt -o windows_http.exe
#include "http_host.h"
int main(void) {
    with_host();
    return test_end("windows_http");
}
