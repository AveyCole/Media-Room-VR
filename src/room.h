#pragma once
#include <stdbool.h>

enum {
	ROOM_BASEMENT_90S = 0,
	ROOM_THEATER = 1,
	ROOM_COUNT = 2
};

void room_init(void);
void room_next(void);
int room_current(void);
const char *room_name(void);
void room_draw(float dimFactor);
unsigned room_wood_tex(void);
unsigned room_speaker_tex(void);
