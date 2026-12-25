// The C functions that the Dart binding adds to sotto.h: open and close with a message port, and commands from the lock screen.
#ifndef SOTTO_DART_H
#define SOTTO_DART_H
#include "sotto.h"
#include <stdbool.h>

typedef struct sotto_dart sotto_dart;
enum { SOTTO_DART_PLAYING, SOTTO_DART_NEXT, SOTTO_DART_PREVIOUS, SOTTO_DART_SEEK, SOTTO_DART_METERED, SOTTO_DART_CHARGING };

// post is NativeApi.postCObject, port the receiving port. config->host is ignored.
SOTTO_API int32_t sotto_dart_open(const sotto_config *config, void *post, int64_t port, sotto_dart **out);
SOTTO_API void sotto_dart_close(sotto_dart *d);     // also called when the isolate ends
SOTTO_API void sotto_dart_free_picture(void *held); // held is that of sotto_picture
SOTTO_API void sotto_dart_show(sotto_dart *d);      // chooses who receives the commands; NULL: nobody
SOTTO_API void sotto_dart_command(int32_t command, int64_t value);

void sotto_dart_phone(sotto_host *host); // in android.c and ios.c: adds files and secrets to the host
#endif
