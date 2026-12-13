#pragma once
#include <stdint.h>

enum {
	SFX_GRAB = 1,
	SFX_INSERT = 2,
	SFX_EJECT = 3,
	SFX_CLICK = 4, SFX_SLIDE = 5,
};

void sfx_play(int kind);
void sfx_render(int16_t *out, int frames);
