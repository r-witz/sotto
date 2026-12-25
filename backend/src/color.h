/* Color Engine: derives the colours of a page from an album cover.
 *
 * One call: the cover goes in, at any size; the accent colours and the blurred picture behind the page come out. It
 * does not read image files, only pixels. It allocates nothing, keeps no state, needs no other library, and may run on
 * any thread (it uses about 45 KB of stack). The same pixels give the same result on every platform tested: see docs/colours.md. */
#ifndef COLOR_ENGINE_H
#define COLOR_ENGINE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(COLOR_ENGINE_SHARED)
#define COLOR_ENGINE_API __declspec(dllexport)
#elif defined(__GNUC__) && !defined(_WIN32)
#define COLOR_ENGINE_API __attribute__((visibility("default")))
#else
#define COLOR_ENGINE_API
#endif

/* The backdrop is 96 x 96 pixels of 4 bytes. */
#define COLOR_ENGINE_SIDE 96
#define COLOR_ENGINE_LENGTH (COLOR_ENGINE_SIDE * COLOR_ENGINE_SIDE * 4)
/* The largest width or height of a cover. */
#define COLOR_ENGINE_MAX_SIDE 8192

typedef struct color_engine_look {
  /* The accent, as 0xRRGGBB. When the cover has almost no colour, it is white on the dark theme and nearly black on the light one. */
  uint32_t fill;    /* buttons, selected items */
  uint32_t line;    /* thin shapes: progress bars, hearts, icons */
  uint32_t text;    /* small text in the accent colour */
  uint32_t on_fill; /* text and icons on fill */
  /* The picture behind the page, as opaque RGBA pixels. Draw it enlarged, at this opacity: text on it then stays readable. */
  float opacity;
  uint8_t backdrop[COLOR_ENGINE_LENGTH];
} color_engine_look;

/* Computes the look of a page with this cover, for the light theme (light is 1) or the dark one (0). rgba holds
 * width x height pixels of 4 bytes (red, green, blue and one that is ignored), row by row from the top, without gaps.
 * There is no need to resize the cover first, as only 124 x 124 points of it are read. Returns 1, or 0 without writing
 * anything when a side is 0 or above COLOR_ENGINE_MAX_SIDE. */
COLOR_ENGINE_API int color_engine_look_of(const uint8_t *rgba, uint32_t width, uint32_t height, int light, color_engine_look *out);

#ifdef __cplusplus
}
#endif
#endif
