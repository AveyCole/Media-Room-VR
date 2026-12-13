// Giant FM-1: drawing into a pixel buffer
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "canvas.h"

typedef struct {
	uint8_t h, pad, first, last;
	const uint8_t *adv, *bw;
	const uint16_t *off;
	const uint8_t *data;
} felucca_font_t;
#include "felucca_font.h"

static inline uint32_t blend(uint32_t d, uint32_t s, int a) {   // s over d, a = 0..255
	if (a >= 255) return s | 0xff000000u;
	if (a <= 0) return d;
	uint32_t r = 0;
	for (int k = 0; k < 24; k += 8) {
		int dv = (d >> k) & 255, sv = (s >> k) & 255;
		r |= (uint32_t)((dv * (255 - a) + sv * a) / 255) << k;
	}
	return r | 0xff000000u;
}
static inline void put(Canvas *c, int x, int y, uint32_t px, int a) {
	if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h) return;
	uint32_t *p = &c->px[y * c->w + x];
	*p = blend(*p, px, a);
}

void cv_clear(Canvas *c, uint32_t px) { for (int i = 0; i < c->w * c->h; i++) c->px[i] = px; }

void cv_rect(Canvas *c, int x, int y, int w, int h, uint32_t px) {
	int a = (int)(px >> 24);
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
	for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
		uint32_t *p = &c->px[yy * c->w + xx];
		*p = blend(*p, px, a);
	}
}
void cv_frame(Canvas *c, int x, int y, int w, int h, uint32_t px) {
	cv_rect(c, x, y, w, 1, px); cv_rect(c, x, y + h - 1, w, 1, px);
	cv_rect(c, x, y + 1, 1, h - 2, px); cv_rect(c, x + w - 1, y + 1, 1, h - 2, px);
}
void cv_line(Canvas *c, int x0, int y0, int x1, int y1, uint32_t px) {
	int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
	int a = (int)(px >> 24);
	for (;;) {
		put(c, x0, y0, px, a);
		if (x0 == x1 && y0 == y1) break;
		int e2 = 2 * e;
		if (e2 >= dy) { e += dy; x0 += sx; }
		if (e2 <= dx) { e += dx; y0 += sy; }
	}
}
void cv_disc(Canvas *c, float cx, float cy, float r, uint32_t px) {
	int a = (int)(px >> 24);
	for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
		for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
			float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
			float cov = r + 0.5f - d;
			if (cov <= 0) continue;
			if (cov > 1) cov = 1;
			put(c, x, y, px, (int)(a * cov));
		}
}

int cv_text_w(const char *s, int scale) {
	int n = 0;
	for (; *s; s++) n++;
	return n * 8 * scale;
}
int cv_text(Canvas *c, const char *s, int x, int y, int scale, uint32_t px, int align) {
	const felucca_font_t *f = &FONT_S;
	int w = cv_text_w(s, scale);
	if (align == 1) x -= w / 2; else if (align == 2) x -= w;
	int a = (int)(px >> 24);
	for (; *s; s++, x += 8 * scale) {
		int ch = (uint8_t)*s;
		if (ch < f->first || ch > f->last) ch = '?';
		if (ch == ' ') continue;
		int gi = ch - f->first, gw = f->bw[gi], bpr = (gw + 1) / 2;
		const uint8_t *gd = f->data + f->off[gi];
		for (int gy = 0; gy < f->h; gy++) for (int gx = 0; gx < gw; gx++) {
			uint8_t v = gd[gy * bpr + gx / 2];
			v = (gx & 1) ? (v & 15) : (v >> 4);
			if (!v) continue;
			int cov = a * v / 15;
			for (int sy = 0; sy < scale; sy++) for (int sx = 0; sx < scale; sx++)
				put(c, x + (gx - f->pad) * scale + sx, y + gy * scale + sy, px, cov);
		}
	}
	return w;
}
