// Tests so_folder_erase on Windows: links, read-only files, a folder of others in the way, and an open file.
// Build it from backend/, and run it with Wine or on Windows:
// zig cc -target x86_64-windows-gnu -std=gnu11 -Isrc tests/windows_files.c src/files.c src/base.c -lbcrypt -o
// windows_files.exe
#include "files.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("%d: %s\n", __LINE__, #x); } } while (0)
static bool there(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }
static void put(const char *p) { int r = so_file_save(p, "x", 1); if (r) { bad++; printf("cannot write %s: %d, %lu\n", p, r, GetLastError()); } }
int main(void) {
    char b[200]; GetTempPathA(150, b); strcat(b, "erase"); for (char *p = b; *p; p++) if (*p == '\\') *p = '/';
    char t[400], u[400];
#define P(...) (snprintf(t, sizeof t, "%s/", b), snprintf(t + strlen(t), 300, __VA_ARGS__), t)
    CHECK(!so_folder_make(P("music"))); put(P("music/song"));
    CHECK(!so_folder_make(P("data/acc/files/deep/er"))); put(P("data/acc/files/deep/er/Größe"));  put(P("data/acc/a")); put(P("data/acc/readonly"));
    SetFileAttributesA(P("data/acc/readonly"), FILE_ATTRIBUTE_READONLY);
    P("music"); strcpy(u, t);
    bool dir_link = CreateSymbolicLinkA(P("data/acc/link"), u, SYMBOLIC_LINK_FLAG_DIRECTORY);
    P("music/song"); strcpy(u, t);
    bool file_link = CreateSymbolicLinkA(P("data/acc/files/linked"), u, 0);
    printf("links made: folder %d, file %d\n", dir_link, file_link);
    P("data"); strcpy(u, t);
    so_folder_erase(u, "acc"); CHECK(there(P("data/acc/a"))); // without the mark of the library nothing happens
    so_folder_mark(P("data/acc")); CHECK(so_folder_ours(t));
    so_folder_erase(u, "acc"); CHECK(!there(P("data/acc")) && !there(P("data/gone-acc")));
    CHECK(there(P("music/song")));
    // What is left of an interrupted deletion, and a folder of others in the way.
    CHECK(!so_folder_make(P("data/acc"))); so_folder_mark(t); put(P("data/acc/b"));
    CHECK(!so_folder_make(P("data/gone-acc"))); put(P("data/gone-acc/not ours"));
    so_folder_erase(u, "acc"); CHECK(!there(P("data/acc")) && there(P("data/gone-acc/not ours")));
    CHECK(!so_folder_make(P("data/acc"))); so_folder_mark(t); put(P("data/acc/b"));
    // A file that is open elsewhere: what is left is deleted the next time.
    CHECK(!so_folder_make(P("data/two/in"))); so_folder_mark(P("data/two")); put(P("data/two/in/open"));
    HANDLE h = CreateFileA(P("data/two/in/open"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL); CHECK(h != INVALID_HANDLE_VALUE);
    so_folder_erase(u, "two"); bool left = there(P("data/two")) || there(P("data/gone-two")); CloseHandle(h);
    if (there(P("data/two"))) { CHECK(so_folder_ours(t)); so_folder_erase(u, "two"); }
    if (there(P("data/gone-two"))) { CHECK(so_folder_ours(t)); so_folder_erase(u, "gone-two"); }
    CHECK(left && !there(P("data/two")) && !there(P("data/gone-two")));
    printf("%d failures\n", bad); return bad;
}
