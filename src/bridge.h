#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <jni.h>

#define MAX_MEDIA_ITEMS 1024

typedef struct {
	int index;
	bool isSeason;
	char title[96];
	char subtitle[64];
	char summary[256];
	int year;
	int episodeCount;
	unsigned thumbTex;       // GL_TEXTURE_2D (0 until poster arrives)
	bool hasThumb;
} MediaItem;

typedef struct {
	int authState;           // 0=init, 1=need PIN, 2=connecting, 3=ready
	char pinCode[16];
	char statusMsg[128];

	int movieCount;
	int seasonCount;
	int totalCount;
	bool libraryDirty;

	int playState;           // 0=idle, 1=loading, 2=playing, 3=paused, 4=error
	bool isPlaying;
	int posMs;
	int durMs;
	int epNum;
	int epCount;
	char epTitle[96];
	float videoAspect;
} BridgeState;

void bridge_init(JavaVM *vm, jobject activity);
void bridge_start_plex(void);
void bridge_init_video_surface(unsigned oesTexId);
bool bridge_update_video_texture(void);
void bridge_play_item(int index);
void bridge_stop(void);
void bridge_toggle_pause(void);
void bridge_seek_rel(int deltaMs);
void bridge_next_ep(void);
void bridge_prev_ep(void);
void bridge_relink_plex(void);
void bridge_poll(void);

// Call on GL render thread once per frame to upload newly downloaded poster thumbnails
void bridge_upload_thumbs(int maxPerFrame);

// Thread-safe accessors
void bridge_get_state(BridgeState *out);
int bridge_get_count(void);
bool bridge_get_item(int index, MediaItem *out);
unsigned bridge_get_thumb_tex(int index);

void bridge_guide(int cmd, char *out, int size);
