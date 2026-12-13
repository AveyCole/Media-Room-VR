// Giant FM-1: drawing into a pixel buffer (the FM-1's 240x240 screen, the labels, the cartridge art).
// Pixels are 0xAABBGGRR (the bytes R, G, B, A in memory), in sRGB.
#pragma once
#include <stdint.h>

typedef struct { uint32_t *px; int w, h; } Canvas;

static inline uint32_t rgb(uint32_t hex) {   // 0xRRGGBB -> a pixel
	return 0xff000000u | ((hex & 0xff) << 16) | (hex & 0xff00) | ((hex >> 16) & 0xff);
}
static inline uint32_t rgba(uint32_t hex, int a) { return (rgb(hex) & 0x00ffffffu) | ((uint32_t)a << 24); }

void cv_clear(Canvas *c, uint32_t px);
void cv_rect(Canvas *c, int x, int y, int w, int h, uint32_t px);           // filled, blended by its alpha
void cv_frame(Canvas *c, int x, int y, int w, int h, uint32_t px);          // an outline, 1 px
void cv_line(Canvas *c, int x0, int y0, int x1, int y1, uint32_t px);
void cv_disc(Canvas *c, float cx, float cy, float r, uint32_t px);
// text in Terminus 16 (the font Faded Signal draws with), scaled by a whole number. align: 0 left, 1 centre, 2 right
int  cv_text(Canvas *c, const char *s, int x, int y, int scale, uint32_t px, int align);
int  cv_text_w(const char *s, int scale);
