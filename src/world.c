#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "world.h"
#include "gfx.h"
#include "canvas.h"
#include "room.h"
#include "bridge.h"
#include "sfx.h"

// ---------------------------------------------------------------- layout constants
static const V3 TV_POS  = { 0.0f, 1.52f, -2.25f };
#define TV_W 2.24f
#define TV_H 1.26f
#define TV_ASPECT (TV_W / TV_H)

static const V3 VCR_POS = { 0.0f, 0.81f, -1.52f };
#define VCR_W 1.12f
#define VCR_H 0.175f
#define VCR_D 0.44f
static const V3 VCR_SLOT_LOCAL = { -0.24f, 0.012f, 0.22f };

// VHS tape dimensions (authentic VHS slipcase proportions)
#define TAPE_W 0.168f
#define TAPE_H 0.248f
// Slipcase walls, slot clearance and tape travel use the same shell dimensions.
#define VHS_LENGTH (TAPE_H-.008f)
#define VHS_DEPTH (TAPE_W-.010f)
#define TAPE_D_MOVIE  0.032f
#define TAPE_D_SEASON 0.046f

// Shelves: 4 rows x 6 cols = 24 tapes per page on each shelf
#define SHELF_ROWS 4
#define SHELF_COLS 6
#define PER_PAGE (SHELF_ROWS * SHELF_COLS)

static V3 shelfPos[2];   // 0 = Movies (left), 1 = TV Seasons (right)
static Q4 shelfRot[2];

enum {
	VCR_BTN_REW = 0,
	VCR_BTN_PLAY,
	VCR_BTN_FF,
	VCR_BTN_PREV,
	VCR_BTN_NEXT,
	VCR_BTN_EJECT,
	VCR_BTN_COUNT
};
static const char *const VCR_BTN_LABELS[VCR_BTN_COUNT] = { "<<", "PLAY", ">>", "|<", ">|", "EJCT" };

enum {
	TAPE_IDLE = 0,

	TAPE_INSERTING,
	TAPE_INSERTED,
	TAPE_EJECTING
};

// Dynamic fallback cover textures for currently visible 48 slots
typedef struct {
	int mediaIdx;        // -1 if empty
	unsigned fallbackTex;
	int builtForIdx;
} SlotVis;

static struct {
	V3 rigPos; float rigYaw;
    float heightStart, heightTarget, heightTime; bool raised, heightPressed; bool centred;
	float timeSec;
	float pollTimer;
	float dimFactor,lightDim,lightRay[2];
    int lightHand,lightsLabel,autoLabel;
    bool manualLight;
	float crtScan;

	BridgeState st;
	int movieIndices[MAX_MEDIA_ITEMS], movieCount;
	int seasonIndices[MAX_MEDIA_ITEMS], seasonCount;
	int page[2];         // current page for movies (0) and seasons (1)

	SlotVis slots[2][PER_PAGE];

	// Active/held/flying tape
	int heldHand;        // -1 or 0/1
	int heldMediaIdx;    // -1 if none
	int heldShelf, heldSlot;
	V3 heldPos, flyFromP;
	Q4 heldRot, flyFromR;
	float flyT;
	bool swapPending;
    int tapeState;       // TAPE_*
	int insertedMediaIdx;
	int insertedShelf, insertedSlot;
	float flapOpen;      // 0..1 VCR dust flap angle

	// Hover & input tracking
	HandIn hands[2];
	int hoverShelf[2], hoverSlot[2];
	int hoverVcrBtn[2];
	int hoverPageBtn[2]; // 0=none, 1=L prev, 2=L next, 3=R prev, 4=R next
	bool gripWas[2], trigWas[2], lowerWas[2], upperWas[2], stickWas[2];

	// Textures
	unsigned oesTex;
	unsigned tvUiTex;
	unsigned osdTex;
	unsigned vfdTex;
	unsigned labelAtlas;
	int lblMovies, lblSeasons, lblPrev, lblNext, lblVcr[VCR_BTN_COUNT];

	float osdTimer;
	char osdLine1[96], osdLine2[96];
	float uiDirtyTimer;
    bool guide,live,vertical[2],overKey[2];
    int keyLabel;
    char rows[1024];
    float guideTimer;
} W;

static uint32_t tvPx[512 * 288];
static uint32_t osdPx[512 * 80];
static uint32_t vfdPx[256 * 64];
static uint32_t coverPx[192 * 288];
static uint32_t atlasPx[1024 * 256];
static int nLabels = 0;

// ---------------------------------------------------------------- helpers
static void boxq(V3 p, Q4 q, V3 s, Col c, float emit) { gfx_draw(MESH_BOX, mtrs(p, q, s), c, 0, NULL, emit); }
static void buzz(Haptic *h, float amp, float sec) { if (amp > h->amp) { h->amp = amp; h->sec = sec; } }

static void to_upper(char *dst, const char *src, size_t cap) {
	size_t i = 0;
	for (; src && src[i] && i + 1 < cap; i++) dst[i] = (char)toupper((unsigned char)src[i]);
	dst[i] = 0;
}

static int add_label(const char *txt, uint32_t hex) {
	int id = nLabels++;
	Canvas c = { atlasPx, 1024, 256 };
	int cx = (id % 4) * 256, cy = (id / 4) * 64;
	int sc = cv_text_w(txt, 2) > 240 ? 1 : 2;
	cv_text(&c, txt, cx + 128, cy + (sc == 2 ? 16 : 24), sc, rgb(hex), 1);
	return id;
}

static void draw_label(int id, V3 p, Q4 q, float w, float h, Col tint) {
	float x = (float)(id % 4) * 256.0f, y = (float)(id / 4) * 64.0f;
	float uv[4] = { x / 1024.0f, y / 256.0f, (x + 256.0f) / 1024.0f, (y + 64.0f) / 256.0f };
	gfx_draw(MESH_QUAD, mtrs(p, q, v3(w, h, 1)), tint, W.labelAtlas, uv, 0.9f);
}

static void show_osd(const char *l1, const char *l2) {
	to_upper(W.osdLine1, l1 ? l1 : "", sizeof W.osdLine1);
	to_upper(W.osdLine2, l2 ? l2 : "", sizeof W.osdLine2);
	W.osdTimer = 3.8f;
}

static void fmt_time(int ms, char *out, size_t cap) {
	if (ms < 0) ms = 0;
	int s = ms / 1000;
	int h = s / 3600;
	int m = (s / 60) % 60;
	int sec = s % 60;
	if (h > 0) snprintf(out, cap, "%d:%02d:%02d", h, m, sec);
	else snprintf(out, cap, "%02d:%02d", m, sec);
}

// ---------------------------------------------------------------- shelf geometry
static void shelf_slot_pose(int sh, int slot, V3 *p, Q4 *q) {
	static const float ROW_Y[SHELF_ROWS] = { 1.68f, 1.32f, 0.96f, 0.60f };
	int r = slot / SHELF_COLS;
	int c = slot % SHELF_COLS;
	float bx = -0.60f + c * 0.24f;
	float by = ROW_Y[r] + 0.015f + TAPE_H * 0.5f + 0.002f;
	*p = vadd(shelfPos[sh], qrot(shelfRot[sh], v3(bx, by, 0.04f)));
	*q = shelfRot[sh];
}

static V3 vcr_btn_pos(int b) {
	float x = 0.235f + (b % 3) * 0.115f;
	float y = (b < 3) ? 0.030f : -0.030f;
	return vadd(VCR_POS, v3(x, y, VCR_D * 0.5f + 0.012f));
}

static V3 page_btn_pos(int sh, bool next) {
	float bx = next ? 0.52f : -0.52f;
	return vadd(shelfPos[sh], qrot(shelfRot[sh], v3(bx, 0.34f, 0.16f)));
}

// ---------------------------------------------------------------- procedural VHS fallback cover
static uint32_t hash_color(const char *s, bool isSeason) {
	uint32_t h = 2166136261u;
	for (; s && *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
	static const uint32_t PAL_M[8] = { 0x8a2828, 0x24486e, 0x265c42, 0x6a325c, 0x804a1e, 0x2d3c52, 0x5c2434, 0x2a585c };
	static const uint32_t PAL_S[8] = { 0x203a5c, 0x4e265a, 0x1e4d3a, 0x5c3a18, 0x3b2c5e, 0x1c4654, 0x5a242c, 0x3a4822 };
	return isSeason ? PAL_S[h & 7] : PAL_M[h & 7];
}

static void build_fallback_cover(SlotVis *sv, const MediaItem *it) {
	Canvas c = { coverPx, 192, 288 };
	uint32_t base = hash_color(it->title, it->isSeason);
	uint32_t acc = it->isSeason ? 0xe8b848 : 0xe85a48;
	cv_clear(&c, rgb(0x14161a));
	cv_rect(&c, 6, 6, 180, 276, rgb(base));
	cv_rect(&c, 6, 6, 180, 34, rgb(0x121418));
	cv_rect(&c, 6, 40, 180, 6, rgb(acc));
	cv_text(&c, it->isSeason ? "COMPLETE SEASON" : "VHS HI-FI", 96, 15, 1, rgb(acc), 1);

	// Word-wrap title onto cover
	char up[96]; to_upper(up, it->title, sizeof up);
	for(int x=8;x<184;x++){
        float u=x/192.f;
        int bend=21*sinf(6*u+it->index*.84f);
        for(int k=0;k<5;k++)cv_rect(&c,x,177+bend+k*7,1,4,rgb(k==0?0xf2c577:k==1?acc:k==2?0x317e82:0x15222c));
    }
    int y = 58;
	const char *p = up;
	for (int line = 0; line < 5 && *p; line++) {
		char buf[18];
		int n = 0, lastSp = -1;
		while (p[n] && n < 15) {
			if (p[n] == ' ') lastSp = n;
			buf[n] = p[n]; n++;
		}
		if (p[n] && lastSp > 3) n = lastSp;
		buf[n] = 0;
		cv_text(&c, buf, 96, y, 1, rgb(0xf4efe4), 1);
		y += 22;
		p += n;
		while (*p == ' ') p++;
	}

	// Bottom badge
	cv_rect(&c, 12, 230, 168, 42, rgb(0x121418));
	char sub[64]; to_upper(sub, it->subtitle, sizeof sub);
	sub[19] = 0;
	cv_text(&c, sub, 96, 244, 1, rgb(0xd8d2c4), 1);

	if (sv->fallbackTex) gfx_tex_update(sv->fallbackTex, 192, 288, coverPx);
	else sv->fallbackTex = gfx_tex_create(192, 288, coverPx, false);
	sv->builtForIdx = it->index;
}

static void refresh_shelf_pages(void) {
	for (int sh = 0; sh < 2; sh++) {
		int *arr = sh == 0 ? W.movieIndices : W.seasonIndices;
		int count = sh == 0 ? W.movieCount : W.seasonCount;
		int maxPage = count > 0 ? (count - 1) / PER_PAGE : 0;
		if (W.page[sh] < 0) W.page[sh] = 0;
		if (W.page[sh] > maxPage) W.page[sh] = maxPage;
		int base = W.page[sh] * PER_PAGE;
		for (int i = 0; i < PER_PAGE; i++) {
			SlotVis *sv = &W.slots[sh][i];
			if (base + i < count) {
				int midx = arr[base + i];
				sv->mediaIdx = midx;
				if (sv->builtForIdx != midx) {
					MediaItem it;
					if (bridge_get_item(midx, &it)) build_fallback_cover(sv, &it);
				}
			} else {
				sv->mediaIdx = -1;
			}
		}
	}
}

static void rebuild_library_lists(void) {
	int n = bridge_get_count();
	W.movieCount = 0;
	W.seasonCount = 0;
	for (int i = 0; i < n; i++) {
		MediaItem it;
		if (!bridge_get_item(i, &it)) continue;
		if (it.isSeason) {
			if (W.seasonCount < MAX_MEDIA_ITEMS) W.seasonIndices[W.seasonCount++] = i;
		} else {
			if (W.movieCount < MAX_MEDIA_ITEMS) W.movieIndices[W.movieCount++] = i;
		}
	}
	refresh_shelf_pages();
}

// ---------------------------------------------------------------- dynamic TV UI, OSD, VFD textures
static const V3 guideKey={.34f,.949f,-1.355f};
static void guide_cmd(int cmd) {
    bridge_guide(cmd,W.rows,sizeof W.rows);
    W.uiDirtyTimer=1;
}
static void draw_guide(Canvas *c) {
    uint32_t mint=rgb(0x75e5ce),white=rgb(0xf5f4ee),soft=rgb(0xadc4d8);
    cv_clear(c,rgb(0x091423));
    cv_text(c,"VRTunarr",10,4,2,mint,0);
    char copy[1024], *rest=copy;
    strcpy(copy,W.rows);
    char *heading=strsep(&rest,"|");
    if(!rest) cv_text(c,heading,256,130,1,white,1);
    else {
        cv_text(c,heading,501,12,1,white,2);
        cv_text(c,"CHANNEL",12,40,1,soft,0);
        cv_text(c,"NOW",160,40,1,soft,0);
        cv_text(c,"NEXT",316,40,1,soft,0);
        for(int i=0;i<6 && rest;i++) {
            char *state=strsep(&rest,"|"),*channel=strsep(&rest,"|"),*now=strsep(&rest,"|"),*next=strsep(&rest,"|");
            if(!channel||!now||!next) break;
            int y=60+i*33;
            bool sel=state[0]=='*';
            cv_rect(c,6,y,500,31,rgb(sel?0x20505a:(i%2?0x132335:0x182c41)));
            if(sel) cv_rect(c,6,y,4,31,mint);
            cv_text(c,channel,13,y+6,1,sel?mint:white,0);
            cv_text(c,now,160,y+6,1,white,0);
            cv_text(c,next,316,y+6,1,soft,0);
            cv_rect(c,160,y+26,140,2,rgb(0x405464));
            cv_rect(c,160,y+26,atoi(state+1)*140/100,2,mint);
        }
    }
    cv_text(c,"Stick  Browse    Left/Right  Page    A  Watch    B  Back",256,265,1,mint,1);
}
static void update_tv_ui_tex(void) {
	Canvas c = { tvPx, 512, 288 };
	if(W.guide) draw_guide(&c);
    else if(W.live) {
        cv_clear(&c,rgb(0x091423));
        cv_text(&c,"VRTunarr",256,92,2,rgb(0x75e5ce),1);
        cv_text(&c,W.st.playState==4?"Stream unavailable":"Tuning live TV...",256,145,1,rgb(0xf5f4ee),1);
        cv_text(&c,"X  Guide     B  Exit live TV",256,196,1,rgb(0xadc4d8),1);
    } else if (W.st.authState == 1) {
		// Plex.tv PIN link screen
		cv_clear(&c, rgb(0x0c151d));
		cv_rect(&c, 16, 16, 480, 256, rgb(0x162835));
		cv_frame(&c, 16, 16, 480, 256, rgb(0xe8a830));
		cv_text(&c, "MEDIA ROOM  -  PLEX SIGN IN", 256, 36, 2, rgb(0xe8a830), 1);
		cv_text(&c, "OPEN ON YOUR PHONE OR PC:", 256, 86, 1, rgb(0xc8d8f0), 1);
		cv_text(&c, "HTTPS://PLEX.TV/LINK", 256, 108, 2, rgb(0xffffff), 1);
		// Big glowing 4-char PIN box
		cv_rect(&c, 126, 146, 260, 74, rgb(0x081226));
		cv_frame(&c, 126, 146, 260, 74, rgb(0x58e0b0));
		char code[24]; to_upper(code, W.st.pinCode[0] ? W.st.pinCode : "----", sizeof code);
		cv_text(&c, code, 256, 162, 4, rgb(0x58f0b8), 1);
		char msg[128]; to_upper(msg, W.st.statusMsg, sizeof msg);
		cv_text(&c, msg, 256, 238, 1, rgb(0x9ab4d8), 1);
	} else if (W.st.authState == 2 || W.st.authState == 0) {
		cv_clear(&c, rgb(0x101b25));
		cv_text(&c, "VIDEO 1", 28, 22, 2, rgb(0x80d4bc), 0);
		char msg[128]; to_upper(msg, W.st.statusMsg[0] ? W.st.statusMsg : "STARTING PLEX...", sizeof msg);
		cv_text(&c, msg, 256, 134, 2, rgb(0xf0f4ff), 1);
	} else if (W.st.playState == 1) {
		// Loading VHS
		cv_clear(&c, rgb(0x091a40));
		cv_text(&c, "PLAY >  LOADING VHS...", 28, 22, 2, rgb(0x80d4bc), 0);
		MediaItem it;
		if (W.insertedMediaIdx >= 0 && bridge_get_item(W.insertedMediaIdx, &it)) {
			char t[96]; to_upper(t, it.title, sizeof t);
			t[28] = 0;
			cv_text(&c, t, 256, 124, 2, rgb(0xffffff), 1);
			char s[64]; to_upper(s, it.subtitle, sizeof s);
			cv_text(&c, s, 256, 164, 1, rgb(0x90d8ff), 1);
		}
		if (W.st.epTitle[0]) {
			char e[96]; to_upper(e, W.st.epTitle, sizeof e);
			e[36] = 0;
			cv_text(&c, e, 256, 198, 1, rgb(0x80d4bc), 1);
		}
	} else if (W.st.playState == 4) {
		cv_clear(&c, rgb(0x280c14));
		cv_text(&c, "TRACKING ERROR", 256, 96, 2, rgb(0xff6868), 1);
		cv_text(&c, "COULD NOT PLAY STREAM - PRESS B TO EJECT", 256, 148, 1, rgb(0xf0d8d8), 1);
	} else {
		// Classic blue VCR idle screen
		cv_clear(&c, rgb(0x0d1a25));
		cv_text(&c, "MEDIA ROOM", 25, 19, 2, rgb(0xe8b477), 0);
        cv_text(&c, "HI-FI   /   STEREO", 485, 23, 1, rgb(0x8ccfc3), 2);
        cv_rect(&c,24,54,464,2,rgb(0x355057));
        for(int i=0;i<3;i++)cv_rect(&c,24+i*16,54,14,3,rgb(i==0?0xd95e42:i==1?0xeab356:0x5bad9f));
		cv_text(&c, "INSERT A VHS TAPE", 256, 73, 2, rgb(0xffffff), 1);

		cv_text(&c,"Left stick up   /   VRTunarr live guide",256,111,1,rgb(0x75e5ce),1);
        char stats[96];
		snprintf(stats, sizeof stats, "%d MOVIES (LEFT)   |   %d SEASONS (RIGHT)", W.movieCount, W.seasonCount);
		cv_text(&c, stats, 256, 134, 1, rgb(0x9be0ff), 1);

		// Show currently hovered VHS info if pointing at one!
		int hIdx = -1;
		for (int h = 0; h < 2; h++) {
			if (W.hoverShelf[h] >= 0 && W.hoverSlot[h] >= 0) {
				hIdx = W.slots[W.hoverShelf[h]][W.hoverSlot[h]].mediaIdx;
			}
		}
		if (W.heldMediaIdx >= 0) hIdx = W.heldMediaIdx;
		if (hIdx >= 0) {
			MediaItem it;
			if (bridge_get_item(hIdx, &it)) {
				cv_rect(&c, 36, 166, 440, 62, rgb(0x06143d));
				cv_frame(&c, 36, 166, 440, 62, rgb(0x80d4bc));
				char t[96]; to_upper(t, it.title, sizeof t); t[28] = 0;
				char s[64]; to_upper(s, it.subtitle, sizeof s); s[40] = 0;
				cv_text(&c, t, 256, 178, 2, rgb(0xffffff), 1);
				cv_text(&c, s, 256, 208, 1, rgb(0x80d4bc), 1);
			}
		} else {
			cv_text(&c, "GRIP: GRAB TAPE (NEAR OR LASER)   B: EJECT", 256, 194, 1, rgb(0xd0dcf8), 1);
			cv_text(&c, "A: PLAY/PAUSE   X: NEXT EP   Y: SWAP ROOM", 256, 218, 1, rgb(0xd0dcf8), 1);
		}

		char rm[64];
		snprintf(rm, sizeof rm, "ROOM: %s", room_name());
		cv_text(&c, rm, 256, 258, 1, rgb(0xcbad85), 1);
	}
	gfx_tex_update(W.tvUiTex, 512, 288, tvPx);
}

static void update_osd_tex(void) {
	Canvas c = { osdPx, 512, 80 };
	cv_clear(&c, rgba(0x040a08, 195));
	cv_frame(&c, 2, 2, 508, 76, rgb(0x52e878));
	cv_text(&c, W.osdLine1, 20, 14, 2, rgb(0x64ff88), 0);
	cv_text(&c, W.osdLine2, 20, 48, 1, rgb(0xd8f8e0), 0);
	gfx_tex_update(W.osdTex, 512, 80, osdPx);
}

static void update_vfd_tex(void) {
	Canvas c = { vfdPx, 256, 64 };
	cv_clear(&c, rgb(0x06100e));
	cv_frame(&c, 2, 2, 252, 60, rgb(0x163830));
	char line[32];
	if (W.st.playState == 2 || W.st.playState == 3) {
		char tm[16]; fmt_time(W.st.posMs, tm, sizeof tm);
		if (W.st.epCount > 1)
			snprintf(line, sizeof line, "%s E%02d %s", W.st.playState == 2 ? ">" : "||", W.st.epNum, tm);
		else
			snprintf(line, sizeof line, "%s  %s", W.st.playState == 2 ? "PLAY" : "PAUS", tm);
		cv_text(&c, line, 128, 20, 2, rgb(0x48f5c8), 1);
	} else if (W.st.playState == 1) {
		cv_text(&c, "LOAD...", 128, 20, 2, rgb(0x48f5c8), 1);
	} else {
		cv_text(&c, "HI-FI VCR", 128, 20, 2, rgb(0x36a88c), 1);
	}
	gfx_tex_update(W.vfdTex, 256, 64, vfdPx);
}

// ---------------------------------------------------------------- init
void world_init(void) {
	memset(&W, 0, sizeof W);
    W.lightHand=-1;
	W.heldHand = -1;
	W.heldMediaIdx = -1;
	W.insertedMediaIdx = -1;
	W.crtScan = 0.28f;
	for (int sh = 0; sh < 2; sh++)
		for (int i = 0; i < PER_PAGE; i++) { W.slots[sh][i].mediaIdx = -1; W.slots[sh][i].builtForIdx = -2; }

	// Left shelf (Movies) and Right shelf (TV Complete Seasons), angled comfortably toward viewer
	shelfPos[0] = v3(-2.05f, 0.0f, -0.55f);
	shelfRot[0] = qaxis(v3(0, 1, 0),  1.08f);
	shelfPos[1] = v3( 2.05f, 0.0f, -0.55f);
	shelfRot[1] = qaxis(v3(0, 1, 0), -1.08f);

	// Label atlas
	memset(atlasPx, 0, sizeof atlasPx);
	W.lblMovies  = add_label("MOVIES", 0xf2c864);
	W.lblSeasons = add_label("TV SEASONS", 0x64d8f2);
	W.lblPrev    = add_label("< PREV", 0xf4efe4);
	W.lblNext    = add_label("NEXT >", 0xf4efe4);
	for (int b = 0; b < VCR_BTN_COUNT; b++) W.lblVcr[b] = add_label(VCR_BTN_LABELS[b], 0xe8f4ec);
	W.lightsLabel=add_label("LIGHTS",0xffdb99);
    W.autoLabel=add_label("AUTO",0xfff1cd);
    W.keyLabel=add_label("VRTunarr",0x98ffea);
    W.labelAtlas = gfx_tex_create(1024, 256, atlasPx, false);

	W.oesTex  = gfx_oes_tex_create();
	W.tvUiTex = gfx_tex_create(512, 288, tvPx, false);
	W.osdTex  = gfx_tex_create(512, 80, osdPx, false);
	W.vfdTex  = gfx_tex_create(256, 64, vfdPx, true);

	room_init();
	bridge_init_video_surface(W.oesTex);
	bridge_start_plex();
	update_tv_ui_tex();
	update_vfd_tex();
}

// Calibrate once per toggle. A fixed offset keeps head and hands in the same space.
static void toggle_height(float eyeY) {
    if(!isfinite(eyeY) || eyeY < .45f || eyeY > 2.5f) return;
    W.raised = !W.raised;
    W.heightStart = W.rigPos.y;
    W.heightTarget = W.raised ? fmaxf(0,1.62f-eyeY) : 0;
    W.heightTime = 0;
}
void world_height(float dt, float eyeY, bool pressed) {
    if(pressed && !W.heightPressed) toggle_height(eyeY);
    W.heightPressed = pressed;
    W.heightTime = fminf(1,W.heightTime+fminf(.05f,fmaxf(dt,0))/.55f);
    float u = W.heightTime;
    W.rigPos.y = u>=1 ? W.heightTarget :
        W.heightStart+(W.heightTarget-W.heightStart)*u*u*(3-2*u);
}

void world_rig(V3 *pos, Q4 *rot) {
	*pos = W.rigPos;
	*rot = qaxis(v3(0, 1, 0), W.rigYaw);
}

static float yaw_of(Q4 q) { V3 f = qrot(q, v3(0, 0, -1)); return atan2f(-f.x, -f.z); }
static void recentre(V3 headStage, Q4 headRotStage) {
	W.rigYaw = -yaw_of(headRotStage);
	V3 target = v3(0.0f, 0.0f, 0.25f);   // seated/standing comfortably in front of TV & VCR
	V3 h = qrot(qaxis(v3(0, 1, 0), W.rigYaw), headStage);
	W.rigPos = v3(target.x - h.x, W.rigPos.y, target.z - h.z);
	W.centred = true;
}

// ---------------------------------------------------------------- ray picking
static bool ray_sphere(V3 ro, V3 rd, V3 c, float r, float *tOut) {
	V3 oc = vsub(ro, c);
	float b = vdot(oc, rd);
	float d = b * b - (vdot(oc, oc) - r * r);
	if (d < 0) return false;
	float t = -b - sqrtf(d);
	if (t < 0.05f || t > 5.5f) return false;
	*tOut = t;
	return true;
}

// The hand and deck have independent ownership. Browsing does not displace a loaded tape.
#define LOAD_SECONDS 1.95f
static float deck_ease(float t,float lo,float hi){
    float u=clampf((t-lo)/(hi-lo),0,1);
    return u*u*(3-2*u);
}
typedef struct { V3 sleeve,tape; Q4 art; } DeckPose;
static DeckPose deck_pose(void){
    float t=W.flyT;
    float align=deck_ease(t,0,.42f),pull=deck_ease(t,.42f,.88f);
    float approach=deck_ease(t,.92f,1.27f),feed=deck_ease(t,1.27f,1.71f);
    float carry=deck_ease(t,.9f,1.76f),drop=deck_ease(t,1.72f,1.93f);
    float d=W.insertedShelf?TAPE_D_SEASON:TAPE_D_MOVIE;
    // Slipcase opening points right. The two pieces separate along one axis.
    Q4 flat=qmul(qaxis(v3(1,0,0),-M_PI/2),qaxis(v3(0,0,1),-M_PI/2));
    V3 start=v3(-.31f,1.05f,-.94f);
    V3 sleeve=vlerp(W.flyFromP,start,align);
    sleeve.y+=.07f*4*align*(1-align);
    V3 tape=vadd(start,v3(.205f*pull,0,0));
    sleeve.x-=.108f*pull;
    V3 slot=vadd(VCR_POS,VCR_SLOT_LOCAL);
    V3 outside=vadd(slot,v3(0,0,VHS_DEPTH*.5f+.035f));
    tape=vlerp(tape,outside,approach);
    tape.z-=(VHS_DEPTH+.070f)*feed;
    // Lift clear of the tape, then settle with the artwork facing up.
    unsigned seed= (unsigned)W.insertedMediaIdx*2654435761u;
    float yaw=(seed&256?-1:1)*(.13f+.001f*(seed%123));
    V3 rest=vadd(VCR_POS,v3(-.22f+.0006f*(seed%129),VCR_H*.5f+.005f+d*.5f,.022f));
    sleeve=vlerp(sleeve,v3(rest.x,1.003f,rest.z),carry);
    sleeve.y+=.054f*4*carry*(1-carry);
    sleeve.y+=(rest.y-1.003f)*drop;
    Q4 art=qmul(qaxis(v3(0,1,0),yaw*deck_ease(t,1.25f,1.89f)),flat);
    return (DeckPose){sleeve,tape,qslerp(W.flyFromR,art,align)};
}
static void begin_load(void){
    W.insertedMediaIdx=W.heldMediaIdx;
    W.insertedShelf=W.heldShelf; W.insertedSlot=W.heldSlot;
    W.flyFromP=W.heldPos; W.flyFromR=W.heldRot;
    W.heldMediaIdx=-1; W.swapPending=false;
    W.flyT=0; W.tapeState=TAPE_INSERTING;
    MediaItem it;
    if(bridge_get_item(W.insertedMediaIdx,&it))show_osd("INSERTING VHS",it.title);
}
static void trigger_eject(void){
    if(W.tapeState!=TAPE_INSERTED && W.tapeState!=TAPE_INSERTING)return;
    if(!W.live)bridge_stop();
    // Reverse at the current pose, including an interrupted insertion.
    if(W.flyT>=.42f)shelf_slot_pose(W.insertedShelf,W.insertedSlot,&W.flyFromP,&W.flyFromR);
    W.tapeState=TAPE_EJECTING;
    if(W.flyT>1.27f)sfx_play(SFX_EJECT);
    show_osd("EJECT","RETURNING VHS TO SHELF");
}
static void deck_update(float dt){
    float before=W.flyT;
    if(W.tapeState==TAPE_INSERTING){
        W.flyT=fminf(LOAD_SECONDS,before+dt);
        if(before<.42f && W.flyT>=.42f)sfx_play(SFX_SLIDE);
        if(before<1.19f && W.flyT>=1.19f)sfx_play(SFX_INSERT);
        if(before<1.92f && W.flyT>=1.92f)sfx_play(SFX_GRAB);
        if(W.flyT>=LOAD_SECONDS){
            W.tapeState=TAPE_INSERTED;
            bridge_play_item(W.insertedMediaIdx);
        }
    }else if(W.tapeState==TAPE_EJECTING){
        if(W.swapPending) W.heldPos=vlerp(W.heldPos,v3(.47f,1.14f,-.95f),fminf(dt*9,1));
        W.flyT=fmaxf(0,before-dt*1.24f);
        if(before>.88f && W.flyT<=.88f)sfx_play(SFX_SLIDE);
        if(W.flyT<=0){
            W.tapeState=TAPE_IDLE; W.insertedMediaIdx=-1;
            if(W.swapPending)begin_load();
        }
    }
    W.flapOpen=deck_ease(W.flyT,1.15f,1.31f)*(1-deck_ease(W.flyT,1.62f,1.77f));
}

    static void press_vcr_btn(int b, Haptic *hap) {
	sfx_play(SFX_CLICK);
	buzz(hap, 0.55f, 0.03f);
	char tm[32], buf[96];
	if(W.live && b!=VCR_BTN_PLAY) {
        if(b==VCR_BTN_EJECT) { W.live=false; bridge_stop(); }
        else { W.guide=true; guide_cmd(100); }
        return;
    }
    switch (b) {
	case VCR_BTN_PLAY:
		bridge_toggle_pause();
		fmt_time(W.st.posMs, tm, sizeof tm);
		snprintf(buf, sizeof buf, "%s  %s", W.st.isPlaying ? "PAUSE ||" : "PLAY >", tm);
		show_osd(buf, W.st.epTitle);
		break;
	case VCR_BTN_REW:
		bridge_seek_rel(-30000);
		show_osd("<< REW  -30 SEC", W.st.epTitle);
		break;
	case VCR_BTN_FF:
		bridge_seek_rel(30000);
		show_osd(">> FF  +30 SEC", W.st.epTitle);
		break;
	case VCR_BTN_PREV:
		bridge_prev_ep();
		show_osd("|< PREVIOUS EPISODE", "");
		break;
	case VCR_BTN_NEXT:
		bridge_next_ep();
		show_osd(">| NEXT EPISODE", "");
		break;
	case VCR_BTN_EJECT:
		trigger_eject();
		break;
	}
}

// ---------------------------------------------------------------- update
// Wall control in the gap between the screen surround and floor lamp.
static V3 light_position(void){return v3(2.43f,1.48f,room_current()==ROOM_THEATER?-2.56f:-2.77f);}
static bool aim_light(int h,V3 ro,V3 rd,float nearest,bool pressed,Haptic *hp){
    V3 lightPlate=light_position();
    bool captured=W.lightHand==h;
    if(!pressed && captured){ W.lightHand=-1; captured=false; }
    if(W.guide || W.heldHand==h || rd.z>=-.01f)return false;
    float t=(lightPlate.z+.045f-ro.z)/rd.z;
    if(t<=0)return false;
    V3 p=vsub(vadd(ro,vmul(rd,t)),lightPlate);
    bool inside=t<nearest && fabsf(p.x)<.157f && fabsf(p.y)<.29f;
    if(!captured&&!inside)return false;
    W.lightRay[h]=t;
    if(!pressed || (W.lightHand>=0&&!captured))return false;
    if(!captured){
        if(W.trigWas[h])return false;
        buzz(hp,.28f,.026f);
        sfx_play(SFX_CLICK);
        if(p.y<-.17f){W.manualLight=false;return true;}
        W.lightHand=h;
        W.manualLight=true;
    }
    if(fabsf(p.x)<.42f)
        W.lightDim=1-clampf((p.y+.13f)/.32f,0,1);
    return true;
}

static void draw_light(void){
    V3 lightPlate=light_position();
    bool over=W.lightRay[0]>0||W.lightRay[1]>0;
    float level=1-(W.manualLight?W.lightDim:W.dimFactor);
    #define LP(x,y,z) vadd(lightPlate,v3(x,y,z))
    #define PLATE(x,y,z,w,h,d,c,e) boxq(LP(x,y,z),qident(),v3(w,h,d),hexcol(c,1),e)
    if(room_current()==ROOM_THEATER)PLATE(0,0,-.117f,.26f,.56f,.22f,0x241e19,0);
    PLATE(0,0,-.013f,.268f,.57f,.038f,0x241e19,0);
    PLATE(0,0,.009f,.254f,.556f,.012f,over?0xffce83:0xb19362,over?.5f:.12f);
    PLATE(0,0,.018f,.24f,.54f,.01f,0x222628,.04f);
    draw_label(W.lightsLabel,LP(0,.232f,.025f),qident(),.32f,.084f,col(1,1,1,1));
    PLATE(.012f,.03f,.024f,.046f,.354f,.005f,0x080909,0);
    for(int j=0;j<=10;j++){
        float y=-.13f+.032f*j;
        PLATE(-.076f,y,.026f,.019f,.014f,.006f,j<=10*level?0xffbb56:0x513b28,.83f);
        PLATE(.081f,y,.026f,j%5?.016f:.032f,.004f,.004f,0xd1bc98,.38f);
    }
    float y=-.13f+.32f*level;
    PLATE(.012f,y,.039f,.108f,.044f,.028f,0xd6c6aa,.36f);
    PLATE(.012f,y,.054f,.092f,.006f,.003f,0x57321a,.44f);
    PLATE(0,-.218f,.03f,.198f,.073f,.014f,W.manualLight?0x353c40:0x186354,.55f);
    draw_label(W.autoLabel,LP(0,-.218f,.039f),qident(),.31f,.088f,col(1,1,1,1));
    #undef PLATE
    #undef LP
}

void world_update(float dt, V3 headStage, Q4 headRotStage, const HandIn hands[2], Haptic hap[2]) {
	if (dt > 0.05f) dt = 0.05f;
	W.timeSec += dt;
	if (!W.centred) recentre(headStage, headRotStage);
	memcpy(W.hands, hands, sizeof W.hands);

	// Poll Plex playback & upload newly downloaded poster thumbs on GL thread
	W.pollTimer += dt;
	if (W.pollTimer >= 0.4f) {
		W.pollTimer = 0.0f;
		bridge_poll();
	}
	bridge_upload_thumbs(3);
	bridge_get_state(&W.st);
	if (W.st.libraryDirty) rebuild_library_lists();

	// Smoothly dim room lights when a movie/show is playing
	float targetDim = (W.st.playState == 2) ? .72f : (W.st.playState == 3 ? .36f : 0.0f);
	if(W.manualLight)targetDim=W.lightDim;
    W.dimFactor += (targetDim-W.dimFactor)*(1-expf(-dt*(W.manualLight?6.f:2.5f)));

	// Update video texture frame if MediaPlayer decoded a new frame
	if (W.st.playState == 2 || W.st.playState == 3) {
		bridge_update_video_texture();
	}

	deck_update(dt);
    // Process both controllers
	for (int h = 0; h < 2; h++) {
		const HandIn *H = &hands[h];
		W.hoverShelf[h] = -1; W.hoverSlot[h] = -1;
		W.hoverVcrBtn[h] = -1; W.hoverPageBtn[h] = 0;
		W.lightRay[h]=0;
        if (!H->valid){if(W.lightHand==h)W.lightHand=-1;continue;}

		V3 ro = H->aimPos;
		V3 rd = qrot(H->aimRot, v3(0, 0, -1));
		float bestT = 99.0f;

		// 1. Check VCR transport buttons (ray or direct hand proximity)
		for (int b = 0; b < VCR_BTN_COUNT; b++) {
			V3 bp = vcr_btn_pos(b);
			float t = 0;
			if (vlen(vsub(H->aimPos, bp)) < 0.08f) { W.hoverVcrBtn[h] = b; bestT = 0; break; }
			if (ray_sphere(ro, rd, bp, 0.065f, &t) && t < bestT) { bestT = t; W.hoverVcrBtn[h] = b; }
		}

		// 2. Check shelf pagination buttons
		for (int sh = 0; sh < 2; sh++) {
			for (int nx = 0; nx < 2; nx++) {
				V3 pp = page_btn_pos(sh, nx == 1);
				float t = 0;
				if (ray_sphere(ro, rd, pp, 0.14f, &t) && t < bestT) {
					bestT = t; W.hoverVcrBtn[h] = -1;
					W.hoverPageBtn[h] = sh * 2 + nx + 1;
				}
			}
		}

		// 3. Check VHS tapes on both shelves (direct hand proximity OR laser ray)
		if (W.hoverVcrBtn[h] < 0 && W.hoverPageBtn[h] == 0) {
			for (int sh = 0; sh < 2; sh++) {
				for (int i = 0; i < PER_PAGE; i++) {
					int midx = W.slots[sh][i].mediaIdx;
					if (midx < 0) continue;
					if (midx == W.insertedMediaIdx && W.tapeState != TAPE_IDLE) continue;
					if (midx == W.heldMediaIdx) continue;
					V3 sp; Q4 sq; shelf_slot_pose(sh, i, &sp, &sq);
					float dist = vlen(vsub(H->gripPos, sp));
					if (dist < 0.19f) {
						bestT = 0; W.hoverShelf[h] = sh; W.hoverSlot[h] = i;
					} else {
						float t = 0;
						if (ray_sphere(ro, rd, sp, 0.13f, &t) && t < bestT) {
							bestT = t; W.hoverShelf[h] = sh; W.hoverSlot[h] = i;
						}
					}
				}
			}
		}

		bool grip = H->squeeze > 0.55f;
		bool trig = H->trigger > 0.55f;
        if(aim_light(h,ro,rd,bestT,trig,&hap[h])){
            W.trigWas[h]=trig;W.gripWas[h]=grip;
            W.overKey[h]=false;
            continue;
        }

		        bool vertical=fabsf(H->stickY)>.68f;
        bool upDown=vertical && !W.vertical[h];
        W.vertical[h]=vertical;
        bool action=H->lower && !W.lowerWas[h];
        bool back=h==1 && H->upper && !W.upperWas[h];
        float keyT;
        W.overKey[h]=ray_sphere(ro,rd,guideKey,.098f,&keyT) && keyT<bestT;
        bool keyTap=W.overKey[h] && trig && !W.trigWas[h];
        bool shortcut=h==0 && upDown && H->stickY>0;
        if(W.guide || ((keyTap || shortcut) && W.heldMediaIdx<0 && W.tapeState!=TAPE_INSERTING) ||
           (W.live && (back || (action && h==0)))) {
            if(W.guide && (back || keyTap)) {
                W.guide=false;
                W.uiDirtyTimer=1;
            } else if(!W.guide && W.live && back) {
                bridge_stop();
                W.live=false;
                W.uiDirtyTimer=1;
            } else if(!W.guide) {
                W.guide=true;
                guide_cmd(100);
            } else if(action && h==1) {
                guide_cmd(101);
                if(!W.rows[0]) {
                    W.live=true;
                    W.guide=false;
                    W.osdTimer=0;
                    if(W.tapeState==TAPE_INSERTED) trigger_eject();
                    show_osd("LIVE TV", "X  GUIDE     B  EXIT LIVE TV");
                }
            } else if(upDown) guide_cmd(H->stickY>0?-1:1);
            else if(fabsf(H->stickX)>.65f && !W.stickWas[h]) guide_cmd(H->stickX>0?6:-6);
            if(keyTap || action || back || upDown) {
                sfx_play(SFX_CLICK);
                buzz(&hap[h],.32f,.022f);
            }
            W.stickWas[h]=fabsf(H->stickX)>.65f;
            W.gripWas[h]=grip; W.trigWas[h]=trig;
            W.lowerWas[h]=H->lower; W.upperWas[h]=H->upper;
            continue;
        }
        // Trigger clicks on VCR buttons or Shelf Page buttons
		if (trig && !W.trigWas[h]) {
			if (W.hoverVcrBtn[h] >= 0) {
				press_vcr_btn(W.hoverVcrBtn[h], &hap[h]);
			} else if (W.hoverPageBtn[h] > 0) {
				int sh = (W.hoverPageBtn[h] - 1) / 2;
				int dir = ((W.hoverPageBtn[h] - 1) % 2) ? 1 : -1;
				W.page[sh] += dir;
				refresh_shelf_pages();
				sfx_play(SFX_CLICK);
				buzz(&hap[h], 0.4f, 0.025f);
			}
		}

		// Grip to pick up a VHS tape
		if (grip && !W.gripWas[h] && W.heldMediaIdx < 0 && (W.tapeState==TAPE_IDLE || W.tapeState==TAPE_INSERTED) && W.hoverShelf[h] >= 0 && W.hoverSlot[h] >= 0) {
			int sh = W.hoverShelf[h], sl = W.hoverSlot[h];
			int midx = W.slots[sh][sl].mediaIdx;
			if (midx >= 0) {
				W.heldHand = h;
				W.heldMediaIdx = midx;
				W.heldShelf = sh;
				W.heldSlot = sl;

				sfx_play(SFX_GRAB);
				buzz(&hap[h], 0.45f, 0.03f);
			}
		}

		// Carrying a held VHS tape
		if (W.heldHand == h) {
			V3 targetP = vadd(H->gripPos, qrot(H->gripRot, v3(0, 0.02f, -0.09f)));
			W.heldPos = targetP;
			W.heldRot = H->gripRot;

			if (!grip) {
				// Released! Check if near VCR slot OR aiming toward VCR/TV
				V3 slotW = vadd(VCR_POS, VCR_SLOT_LOCAL);
				float dSlot = vlen(vsub(W.heldPos, slotW));
				float tVcr = 0;
				bool aimingVcr = ray_sphere(ro, rd, VCR_POS, 0.65f, &tVcr) || ray_sphere(ro, rd, TV_POS, 1.35f, &tVcr);
				if (dSlot < 0.65f || aimingVcr) {
					if(W.live){bridge_stop();W.live=false;}
                    if(W.insertedMediaIdx>=0){
                        W.swapPending=true;
                        trigger_eject();
                    }else begin_load();
                    buzz(&hap[h],.7f,.08f);
                } else W.heldMediaIdx=-1;

    W.heldHand = -1;
			}
		}

		// Controller shortcut buttons
		if (H->lower && !W.lowerWas[h]) {
			if (h == 1) { // A button: Play/Pause
				press_vcr_btn(VCR_BTN_PLAY, &hap[h]);
			} else {      // X button: Next Episode (or toggle CRT scanlines if movie)
				if (W.st.epCount > 1) press_vcr_btn(VCR_BTN_NEXT, &hap[h]);
				else {
					W.crtScan = W.crtScan > 0.1f ? 0.0f : 0.30f;
					show_osd(W.crtScan > 0.1f ? "CRT SCANLINES: ON" : "CRT SCANLINES: OFF", "");
					sfx_play(SFX_CLICK);
				}
			}
		}
		if (H->upper && !W.upperWas[h]) {
			if (h == 1) { // B button: Eject tape
				trigger_eject();
				buzz(&hap[h], 0.5f, 0.04f);
			} else {      // Y button: Swap Room!
				room_next();
				sfx_play(SFX_CLICK);
				show_osd("ROOM CHANGED", room_name());
				buzz(&hap[h], 0.4f, 0.03f);
			}
		}

		// Thumbstick: Left stick turns shelf pages (or Prev/Next ep); Right stick seeks -30s/+30s while playing or snap-turns!
		bool stickPush = fabsf(H->stickX) > 0.65f;
		if (stickPush && !W.stickWas[h]) {
			int dir = H->stickX > 0 ? 1 : -1;
			if (h == 0) {
				int sh = (W.hoverShelf[0] >= 0) ? W.hoverShelf[0] : (W.hoverShelf[1] >= 0 ? W.hoverShelf[1] : 0);
				W.page[sh] += dir;
				refresh_shelf_pages();
				sfx_play(SFX_CLICK);
			} else {
				if (W.st.playState == 2 || W.st.playState == 3) {
					press_vcr_btn(dir > 0 ? VCR_BTN_FF : VCR_BTN_REW, &hap[h]);
				} else {
					W.rigYaw -= dir * 0.52f;
				}
			}
		}
		W.stickWas[h] = stickPush;
		W.gripWas[h]  = grip;
		W.trigWas[h]  = trig;
		W.lowerWas[h] = H->lower;
		W.upperWas[h] = H->upper;
	}

	if (W.osdTimer > 0.0f) {
		W.osdTimer -= dt;
		update_osd_tex();
	}

	if(W.guide && (W.guideTimer+=dt)>.5f) { W.guideTimer=0; guide_cmd(0); }
    W.uiDirtyTimer += dt;
	if (W.uiDirtyTimer >= 0.25f) {
		W.uiDirtyTimer = 0.0f;
		update_tv_ui_tex();
		update_vfd_tex();
	}
}

// ---------------------------------------------------------------- rendering
static void boxt(V3 p, Q4 q, V3 s, uint32_t hex, unsigned tex, float emit) {
	gfx_draw(MESH_BOX, mtrs(p, q, s), hexcol(hex, 1), tex, NULL, emit);
}

static void draw_tv_and_console(void) {
	unsigned wood = room_wood_tex();
	unsigned spk  = room_speaker_tex();

	// Walnut wood-grained 90s entertainment console with beveled top & plinth base
	boxt(v3(0.0f, 0.36f, -2.18f), qident(), v3(2.64f, 0.68f, 0.68f), 0xc8b8a8, wood, 0);
	boxt(v3(0.0f, 0.72f, -2.16f), qident(), v3(2.74f, 0.045f, 0.74f), 0xd8c8b8, wood, 0);
	boxq(v3(0.0f, 0.025f, -2.18f), qident(), v3(2.58f, 0.05f, 0.64f), hexcol(0x1f140c, 1), 0);
	// Smoked-glass center bay + wood side doors with brass handles
	boxq(v3(0.0f, 0.36f, -1.835f), qident(), v3(0.76f, 0.52f, 0.02f), hexcol(0x0c0e12, 1), 0);
	boxt(v3(-0.84f, 0.36f, -1.835f), qident(), v3(0.84f, 0.54f, 0.025f), 0xb09c88, wood, 0);
	boxt(v3( 0.84f, 0.36f, -1.835f), qident(), v3(0.84f, 0.54f, 0.025f), 0xb09c88, wood, 0);
	boxq(v3(-0.48f, 0.38f, -1.815f), qident(), v3(0.025f, 0.09f, 0.025f), hexcol(0xc8a448, 1), 0.12f);
	boxq(v3( 0.48f, 0.38f, -1.815f), qident(), v3(0.025f, 0.09f, 0.025f), hexcol(0xc8a448, 1), 0.12f);

	for(int j=0;j<3;j++){
        float y=.19f+j*.157f;
        boxq(v3(0,y,-1.814f),qident(),v3(.695f,.139f,.03f),hexcol(0x24272c,1),0);
        boxq(v3(-.08f,y,-1.795f),qident(),v3(.328f,.065f,.013f),hexcol(0x080e12,1),0);
        for(int k=0;k<7;k++)boxq(v3(-.207f+.021f*k,y,-1.787f),qident(),v3(.012f,.009f,.004f),hexcol(k<5?0x69bbae:0xb46535,1),.58f);
        gfx_draw(MESH_CYL,mtrs(v3(.242f,y,-1.782f),qaxis(v3(1,0,0),M_PI/2),v3(.091f,.04f,.091f)),hexcol(0x65635e,1),0,NULL,.04f);
    }
    bool theater=room_current()==ROOM_THEATER;
    float screenW=theater?3.12f:TV_W,screenH=screenW/TV_ASPECT,cy=theater?1.57f:1.605f;
    if(theater){
        boxq(v3(0,cy,-2.31f),qident(),v3(screenW+.138f,screenH+.12f,.118f),hexcol(0x07080b,1),0);
        boxq(v3(0,cy,-2.252f),qident(),v3(screenW+.038f,screenH+.038f,.008f),hexcol(0x453d37,1),0);
    }else{
    // Chunky 90s Rear-Projection / Big-Screen CRT TV Cabinet
	// Rear CRT housing taper
	boxq(v3(TV_POS.x, cy - 0.06f, TV_POS.z - 0.34f), qident(), v3(TV_W + 0.04f, TV_H + 0.10f, 0.28f), hexcol(0x14161a, 1), 0);
	// Main front cabinet body (tall enough for lower speaker grille chin)
	boxq(v3(TV_POS.x, cy - 0.052f, TV_POS.z - 0.14f), qident(), v3(TV_W + 0.24f, TV_H + 0.337f, 0.28f), hexcol(0x1e2026, 1), 0);
	// Lower woven fabric TV speaker grille chin
	boxt(v3(TV_POS.x, cy - TV_H * 0.5f - 0.143f, TV_POS.z + 0.002f), qident(), v3(TV_W + 0.14f, 0.133f, 0.014f), 0x888c94, spk, 0);
	// Metallic brushed-aluminum brand badge centered under screen
	boxq(v3(TV_POS.x, cy - TV_H * 0.5f - 0.042f, TV_POS.z + 0.008f), qident(), v3(0.18f, 0.028f, 0.008f), hexcol(0xa8b0ba, 1), 0.12f);
	// Stepped inner black glass bezel
	boxq(v3(TV_POS.x, cy, TV_POS.z - 0.004f), qident(), v3(TV_W + 0.08f, TV_H + 0.08f, 0.018f), hexcol(0x090a0d, 1), 0);
	// Power LED + stereo indicator
	Col ledCol = (W.st.playState == 2) ? hexcol(0x48f078, 1) : hexcol(0xf05848, 1);
	boxq(v3(TV_POS.x + TV_W * 0.44f, cy - TV_H * 0.5f - 0.042f, TV_POS.z + 0.010f), qident(), v3(0.026f, 0.014f, 0.008f), ledCol, 1.0f);

	}
    // TV Screen
	M4 scrM = mtrs(v3(TV_POS.x, cy, TV_POS.z + 0.008f), qident(), v3(screenW, screenH, 1));
	if (!W.guide && (W.st.playState == 2 || W.st.playState == 3)) {
		gfx_draw_tv_oes(scrM, W.oesTex, theater?0:W.crtScan, W.timeSec, W.st.videoAspect, TV_ASPECT);
	} else {
		gfx_draw(MESH_QUAD, scrM, col(1, 1, 1, 1), W.tvUiTex, NULL, 1.0f);
	}

	// Translucent VCR OSD overlay banner when active during playback
	if (!W.guide && W.osdTimer > 0.0f && (W.st.playState == 2 || W.st.playState == 3)) {
		float a = W.osdTimer < 0.6f ? W.osdTimer / 0.6f : 1.0f;
		M4 osdM = mtrs(v3(TV_POS.x, cy + screenH * 0.38f, TV_POS.z + 0.018f), qident(), v3(TV_W * 0.78f, 0.24f, 1));
		gfx_draw(MESH_QUAD, osdM, col(1, 1, 1, a), W.osdTex, NULL, 1.0f);
	}
}

static void draw_vcr(void) {
	unsigned wood = room_wood_tex();
	// Matching walnut wood-grained VCR stand with open lower shelf
	boxt(v3(VCR_POS.x, 0.695f, VCR_POS.z), qident(), v3(1.24f, 0.036f, 0.58f), 0xd4c2b0, wood, 0);
	boxt(v3(VCR_POS.x, 0.24f,  VCR_POS.z), qident(), v3(1.18f, 0.030f, 0.54f), 0xc0ae9c, wood, 0);
	boxt(v3(VCR_POS.x - 0.57f, 0.35f, VCR_POS.z), qident(), v3(0.045f, 0.68f, 0.54f), 0xbaa896, wood, 0);
	boxt(v3(VCR_POS.x + 0.57f, 0.35f, VCR_POS.z), qident(), v3(0.045f, 0.68f, 0.54f), 0xbaa896, wood, 0);

	// 4 Chrome Hi-Fi rubber isolation feet under the VCR
	for (int sx = -1; sx <= 1; sx += 2) {
		for (int sz = -1; sz <= 1; sz += 2) {
			gfx_draw(MESH_CYL, mtrs(vadd(VCR_POS, v3(sx * 0.47f, -VCR_H * 0.5f - 0.010f, sz * 0.16f)), qident(), v3(0.055f, 0.020f, 0.055f)),
			         hexcol(0x8a9098, 1), 0, NULL, 0.05f);
		}
	}

	// VCR Brushed-Black Metal Chassis
	boxq(VCR_POS, qident(), v3(VCR_W, VCR_H, VCR_D), hexcol(0x17191e, 1), 0);
	// Top cover slight bevel + brushed metallic front trim lines
	boxq(vadd(VCR_POS, v3(0, VCR_H * 0.5f + 0.002f, -0.01f)), qident(), v3(VCR_W - 0.02f, 0.006f, VCR_D - 0.04f), hexcol(0x20232a, 1), 0);
	boxq(vadd(VCR_POS, v3(0,  0.074f, VCR_D * 0.5f + 0.002f)), qident(), v3(VCR_W - 0.02f, 0.006f, 0.006f), hexcol(0x909aa4, 1), 0.12f);
	boxq(vadd(VCR_POS, v3(0, -0.074f, VCR_D * 0.5f + 0.002f)), qident(), v3(VCR_W - 0.02f, 0.005f, 0.006f), hexcol(0x4a5058, 1), 0.05f);

	bool lit=W.overKey[0]||W.overKey[1]||W.guide;
    boxq(guideKey,qident(),v3(.33f,.100f,.154f),hexcol(0x171f28,1),0);
    boxq(vadd(guideKey,v3(0,0,.078f)),qident(),v3(.308f,.079f,.01f),hexcol(lit?0x28675f:0x0a3035,1),.64f);
    draw_label(W.keyLabel,vadd(guideKey,v3(0,0,.085f)),qident(),.44f,.12f,col(1,1,1,1));
    // Far Left (x = -0.47): Power button, standby/power LED, and rotary tracking knob
	boxq(vadd(VCR_POS, v3(-0.475f, 0.022f, VCR_D * 0.5f + 0.008f)), qident(), v3(0.055f, 0.028f, 0.014f), hexcol(0x282d36, 1), 0);
	Col pwrLed = (W.st.playState == 2 || W.st.playState == 3) ? hexcol(0x42f078, 1) : hexcol(0xe84838, 1);
	boxq(vadd(VCR_POS, v3(-0.475f, 0.050f, VCR_D * 0.5f + 0.006f)), qident(), v3(0.022f, 0.008f, 0.006f), pwrLed, 1.0f);
	gfx_draw(MESH_CYL, mtrs(vadd(VCR_POS, v3(-0.475f, -0.028f, VCR_D * 0.5f + 0.012f)), qaxis(v3(1, 0, 0), (float)M_PI / 2), v3(0.036f, 0.022f, 0.036f)),
	         hexcol(0x323742, 1), 0, NULL, 0);

	// Left-Center (x = -0.24, spans -0.37..-0.11): Motorized VHS Tape Loading Bay (well clear of VFD!)
	V3 slotC = vadd(VCR_POS, VCR_SLOT_LOCAL);
	// Chrome-accent outer slot bezel
	boxq(vadd(slotC, v3(0, 0, -0.004f)), qident(), v3(VHS_LENGTH+.032f, 0.076f, 0.012f), hexcol(0x2a2e36, 1), 0);
	// Deep dark interior cassette cavity
	boxq(vadd(slotC, v3(0, 0, -0.001f)), qident(), v3(VHS_LENGTH+.012f, 0.058f, 0.010f), hexcol(0x040507, 1), 0);
	// Hinged VHS dust flap (swings inward/upward when a tape enters)
	Q4 flapQ = qaxis(v3(1, 0, 0), -W.flapOpen * 1.35f);
	V3 flapP = vadd(slotC, v3(0, 0.026f - 0.026f * cosf(W.flapOpen * 1.35f), 0.005f - 0.024f * sinf(W.flapOpen * 1.35f)));
	boxq(flapP, flapQ, v3(VHS_LENGTH+.008f, 0.052f, 0.006f), hexcol(0x232730, 1), 0);
	// Subtle gold "HI-FI" stripe on the dust flap
	boxq(vadd(flapP, qrot(flapQ, v3(0, 0, 0.004f))), flapQ, v3(0.16f, 0.006f, 0.002f), hexcol(0xc8a448, 1), 0.2f);

	// Center (x = +0.035, spans -0.070..+0.140 — 4cm clean gap from tape slot!): Smoked-glass VFD window
	boxq(vadd(VCR_POS, v3(0.035f, 0.0f, VCR_D * 0.5f + 0.002f)), qident(), v3(0.218f, 0.076f, 0.008f), hexcol(0x0b0e12, 1), 0);
	gfx_draw(MESH_QUAD, mtrs(vadd(VCR_POS, v3(0.035f, 0.0f, VCR_D * 0.5f + 0.007f)), qident(), v3(0.204f, 0.060f, 1)),
	         col(1, 1, 1, 1), W.vfdTex, NULL, 1.0f);

	// Right (x = +0.235..+0.465): 6 Tactile Transport Buttons with metallic surround
	boxq(vadd(VCR_POS, v3(0.350f, 0.0f, VCR_D * 0.5f + 0.001f)), qident(), v3(0.355f, 0.118f, 0.006f), hexcol(0x111318, 1), 0);
	for (int b = 0; b < VCR_BTN_COUNT; b++) {
		bool hov = (W.hoverVcrBtn[0] == b || W.hoverVcrBtn[1] == b);
		bool act = (b == VCR_BTN_PLAY && W.st.playState == 2);
		Col bc = hov ? hexcol(0x52e898, 1) : (act ? hexcol(0x289058, 1) : hexcol(0x2b303a, 1));
		V3 bp = vcr_btn_pos(b);
		boxq(bp, qident(), v3(0.098f, 0.044f, 0.018f), bc, hov ? 0.55f : (act ? 0.35f : 0.05f));
		draw_label(W.lblVcr[b], vadd(bp, v3(0, 0, 0.011f)), qident(), 0.088f, 0.032f, col(1, 1, 1, 1));
	}
}

// A standard VHS shell, separate from the taller retail sleeve.
static void draw_cassette(V3 p){
    boxq(p,qident(),v3(VHS_LENGTH-.002f,.024f,VHS_DEPTH),hexcol(0x15171b,1),.12f);
    boxq(vadd(p,v3(0,0,-.5f*VHS_DEPTH+.008f)),qident(),v3(VHS_LENGTH,.025f,.018f),hexcol(0x303034,1),.09f);
    boxq(vadd(p,v3(0,0,VHS_DEPTH*.5f+.0005f)),qident(),v3(.178f,.015f,.001f),hexcol(0xe4dcc5,1),.22f);
    boxq(vadd(p,v3(-.060f,0,VHS_DEPTH*.5f+.0013f)),qident(),v3(.046f,.009f,.001f),hexcol(0xa54528,1),.19f);
    for(int sign=-1;sign<=1;sign+=2){
        V3 hub=vadd(p,v3(sign*.066f,.0123f,.006f));
        boxq(hub,qident(),v3(.072f,.001f,.080f),hexcol(0x504e4a,1),.14f);
        for(int j=0;j<4;j++){
            float size=j==0?.068f:j==1?(sign<0?.062f:.040f):j==2?.028f:.013f;
            int color=j==0?0x969289:j==1?0x31201b:j==2?0xe5dfca:0x191b1c;
            gfx_draw(MESH_CYL,mtrs(vadd(hub,v3(0,.00045f*(j+1),0)),qident(),v3(size,.00045f,size)),hexcol(color,1),0,NULL,.22f);
        }
        for(int j=0;j<6;j++)boxq(vadd(p,v3(sign*.110f,.0123f,.036f-j*.012f)),qident(),v3(.009f,.001f,.002f),hexcol(0x46464a,1),.12f);
    }
    boxq(vadd(p,v3(0,.0126f,.003f)),qident(),v3(.054f,.001f,.076f),hexcol(0xdcd5bb,1),.25f);
    for(int i=0;i<3;i++)boxq(vadd(p,v3(0,.0133f,.019f+i*.005f)),qident(),v3(.046f,.0005f,.003f),hexcol(i==0?0xb36830:i==1?0xb84120:0x453331,1),.15f);
}

static unsigned case_art(int idx,int which){
    static SlotVis art[2];
    SlotVis *sv=&art[which];
    if(!bridge_get_thumb_tex(idx) && (!sv->fallbackTex||sv->builtForIdx!=idx)){
        MediaItem it;
        if(bridge_get_item(idx,&it)){build_fallback_cover(sv,&it);sv->builtForIdx=idx;}
    }
    return sv->fallbackTex;
}

static void draw_vhs_tape(V3 pos, Q4 rot, int mediaIdx, unsigned fallbackTex, bool isSeason, bool highlight, bool open) {
	float d = isSeason ? TAPE_D_SEASON : TAPE_D_MOVIE;
	// Outer cardboard slipcase sleeve
	Col sleeve = isSeason ? hexcol(0x262018, 1) : hexcol(0x1a1c20, 1);
	if (highlight) sleeve = hexcol(0x3a544a, 1);
	    if(open){
        // Five thin walls leave a real opening on the long axis.
        for(int side=-1;side<=1;side+=2){
            boxq(vadd(pos,qrot(rot,v3(0,0,side*(d*.5f-.00075f)))),rot,
                 v3(TAPE_W,TAPE_H,.0015f),sleeve,.12f);
            boxq(vadd(pos,qrot(rot,v3(side*(TAPE_W*.5f-.001f),0,0))),rot,
                 v3(.002f,TAPE_H,d),sleeve,.14f);
        }
        boxq(vadd(pos,qrot(rot,v3(0,-TAPE_H*.5f+.001f,0))),rot,v3(TAPE_W,.002f,d),sleeve,.12f);
    }else{
        boxq(pos,rot,v3(TAPE_W,TAPE_H,d),sleeve,highlight?.22f:0);
        boxq(vadd(pos,qrot(rot,v3(0,TAPE_H*.5f+.001f,0))),rot,v3(VHS_DEPTH,.003f,.024f),hexcol(0x101116,1),0);
    }
    if(isSeason)boxq(vadd(pos,qrot(rot,v3(0,TAPE_H*.47f,d*.5f+.0023f))),rot,
        v3(TAPE_W,.007f,.0006f),hexcol(0xdca83c,1),.22f);

    // Front cover art (real Plex poster once downloaded, else retro VHS sleeve)
	unsigned tex = bridge_get_thumb_tex(mediaIdx);
	if (!tex) tex = fallbackTex;
	if (tex) {
		V3 front = qrot(rot, v3(0, 0, d * 0.5f + 0.0018f));
		gfx_draw(MESH_QUAD, mtrs(vadd(pos, front), rot, v3(TAPE_W - 0.006f, TAPE_H - 0.008f, 1)),
		         col(1, 1, 1, 1), tex, NULL, highlight ? 0.38f : 0.14f);
	}
}

static void draw_shelves(void) {
	unsigned wood = room_wood_tex();
	Col back = hexcol(0x1e130c, 1);
	for (int sh = 0; sh < 2; sh++) {
		Col edge = sh == 0 ? hexcol(0xdca840, 1) : hexcol(0x4ec0e0, 1);
		#define SP(x, y, z) vadd(shelfPos[sh], qrot(shelfRot[sh], v3(x, y, z)))
		// Wood-grained bookcase sides, back, crown top, and plinth base
		boxt(SP(-0.80f, 1.05f, 0), shelfRot[sh], v3(0.045f, 2.10f, 0.30f), 0xb8a490, wood, 0);
		boxt(SP( 0.80f, 1.05f, 0), shelfRot[sh], v3(0.045f, 2.10f, 0.30f), 0xb8a490, wood, 0);
		boxq(SP(0, 1.05f, -0.14f), shelfRot[sh], v3(1.60f, 2.10f, 0.02f), back, 0);
		boxt(SP(0, 0.04f, 0), shelfRot[sh], v3(1.62f, 0.08f, 0.31f), 0x9c8874, wood, 0);
		boxt(SP(0, 2.11f, 0), shelfRot[sh], v3(1.70f, 0.055f, 0.35f), 0xc8b4a0, wood, 0);
		// 4 walnut shelf boards with warm recessed under-shelf accent strip
		for (int r = 0; r < SHELF_ROWS; r++) {
			float y = 0.60f + r * 0.36f;
			boxt(SP(0, y, 0), shelfRot[sh], v3(1.60f, 0.032f, 0.30f), 0xc4b09c, wood, 0);
			boxq(SP(0, y + 0.017f, 0.151f), shelfRot[sh], v3(1.56f, 0.004f, 0.004f), edge, 0.65f);
		}
		// Header plaque
		boxt(SP(0, 2.22f, 0.0f), shelfRot[sh], v3(0.96f, 0.22f, 0.03f), 0x6e543c, wood, 0);
		draw_label(sh == 0 ? W.lblMovies : W.lblSeasons, SP(0, 2.22f, 0.018f), shelfRot[sh], 0.88f, 0.18f, col(1, 1, 1, 1));

		// Pagination buttons (< PREV / NEXT >) at bottom
		for (int nx = 0; nx < 2; nx++) {
			int pid = sh * 2 + nx + 1;
			bool hov = (W.hoverPageBtn[0] == pid || W.hoverPageBtn[1] == pid);
			V3 pp = page_btn_pos(sh, nx == 1);
			boxq(pp, shelfRot[sh], v3(0.42f, 0.14f, 0.04f), hov ? edge : hexcol(0x282420, 1), hov ? 0.5f : 0.08f);
			draw_label(nx ? W.lblNext : W.lblPrev, vadd(pp, qrot(shelfRot[sh], v3(0, 0, 0.024f))), shelfRot[sh], 0.36f, 0.10f, col(1, 1, 1, 1));
		}

		// VHS Tapes on this shelf
		for (int i = 0; i < PER_PAGE; i++) {
			SlotVis *sv = &W.slots[sh][i];
			if (sv->mediaIdx < 0) continue;
			if (sv->mediaIdx == W.insertedMediaIdx && W.tapeState != TAPE_IDLE) continue;
			if (sv->mediaIdx == W.heldMediaIdx) continue;
			V3 sp; Q4 sq; shelf_slot_pose(sh, i, &sp, &sq);
			bool hov = (W.hoverShelf[0] == sh && W.hoverSlot[0] == i) || (W.hoverShelf[1] == sh && W.hoverSlot[1] == i);
			if (hov) sp = vadd(sp, qrot(sq, v3(0, 0, 0.035f)));   // pop tape forward slightly when hovered!
			draw_vhs_tape(sp, sq, sv->mediaIdx, sv->fallbackTex, sh == 1, hov,false);
		}
		#undef SP
	}

	    if(W.heldMediaIdx>=0){
        draw_vhs_tape(W.heldPos,W.heldRot,W.heldMediaIdx,case_art(W.heldMediaIdx,0),W.heldShelf==1,true,false);
    }
    if(W.insertedMediaIdx>=0){
        DeckPose pose=deck_pose();
        bool open=W.flyT>=.42f;
        draw_vhs_tape(pose.sleeve,pose.art,W.insertedMediaIdx,case_art(W.insertedMediaIdx,1),W.insertedShelf==1,false,open);
        if(open && W.flyT<1.71f)draw_cassette(pose.tape);
    }


}

static void draw_hands(void) {
	for (int h = 0; h < 2; h++) {
		const HandIn *H = &W.hands[h];
		if (!H->valid) continue;
		Col tint = (h == 0) ? hexcol(0x52e0c0, 1) : hexcol(0xf09458, 1);
		// Sleek retro remote / controller wand
		Q4 along = qmul(H->aimRot, qaxis(v3(1, 0, 0), -(float)M_PI / 2));
		gfx_draw(MESH_CYL, mtrs(H->aimPos, along, v3(0.034f, 0.13f, 0.034f)), hexcol(0x22262e, 1), 0, NULL, 0);
		gfx_draw(MESH_SPHERE, mtrs(vadd(H->aimPos, qrot(H->aimRot, v3(0, 0, -0.07f))), H->aimRot, v3(0.024f, 0.024f, 0.024f)), tint, 0, NULL, 0.7f);

		// Subtle laser pointer beam (brightens when hovering a tape or button)
		bool active = (W.lightRay[h]>0 || W.overKey[h] || W.hoverShelf[h] >= 0 || W.hoverVcrBtn[h] >= 0 || W.hoverPageBtn[h] > 0 || W.heldHand == h);
		float len = W.lightRay[h]>0 ? fmaxf(.01f,W.lightRay[h]-.06f) : active ? 2.4f : 0.85f;
		V3 mid = vadd(H->aimPos, qrot(H->aimRot, v3(0, 0, -len * 0.5f - 0.06f)));
		Col beam = col(tint.r, tint.g, tint.b, active ? 0.75f : 0.22f);
		gfx_draw(MESH_CYL, mtrs(mid, along, v3(active ? 0.005f : 0.0025f, len, active ? 0.005f : 0.0025f)), beam, 0, NULL, 1.0f);
	}
}

void world_render(void) {
	gfx_room_level(1-.89f*W.dimFactor);
    room_draw(W.dimFactor);
    draw_light();
	draw_tv_and_console();
	draw_vcr();
	draw_shelves();
	draw_hands();
}

void world_audio(int16_t *out, int frames) {
	sfx_render(out, frames);
}

void world_pause(void) {
	if (W.st.playState == 2) bridge_toggle_pause();
}
