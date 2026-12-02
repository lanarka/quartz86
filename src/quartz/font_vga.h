#ifndef FONT_VGA_H
#define FONT_VGA_H
#include <stdint.h>
#define FONT_W 8
#define FONT_H 16
extern const int font_glyph_count;
extern const uint16_t font_codepoints[];      // sorted ascending
extern const uint8_t font_bitmaps[][16];      // one 8x16 glyph per codepoint above
#endif
