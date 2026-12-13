#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "vmath.h"

typedef struct {
	bool valid;
	V3 gripPos, aimPos;
	Q4 gripRot, aimRot;
	float trigger, squeeze;
	float stickX, stickY;
	bool lower, upper;
} HandIn;

typedef struct { float amp, sec; } Haptic;

void world_init(void);
void world_height(float dt, float eyeY, bool pressed);
void world_rig(V3 *pos, Q4 *rot);
void world_update(float dt, V3 headStage, Q4 headRotStage, const HandIn hands[2], Haptic hap[2]);
void world_render(void);
void world_audio(int16_t *out, int frames);
void world_pause(void);
