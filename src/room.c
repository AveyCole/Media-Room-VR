#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "room.h"
#include "gfx.h"

static int curRoom = ROOM_BASEMENT_90S;
static unsigned woodWallTex, woodFurnTex, carpetTex, rugTex, ceilingTex, velvetTex, speakerTex;

static void box(V3 p, V3 s, uint32_t hex, unsigned tex, float emit) {
	gfx_draw(MESH_BOX, mtrs(p, qident(), s), hexcol(hex, 1), tex, NULL, emit);
}
static void boxr(V3 p, Q4 q, V3 s, uint32_t hex, unsigned tex, float emit) {
	gfx_draw(MESH_BOX, mtrs(p, q, s), hexcol(hex, 1), tex, NULL, emit);
}
static void cyl(V3 p, V3 s, uint32_t hex, float emit) {
	gfx_draw(MESH_CYL, mtrs(p, qident(), s), hexcol(hex, 1), 0, NULL, emit);
}

static uint32_t pack_rgba(int r, int g, int b) {
	if (r < 0) r = 0; if (r > 255) r = 255;
	if (g < 0) g = 0; if (g > 255) g = 255;
	if (b < 0) b = 0; if (b > 255) b = 255;
	return 0xff000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

static void make_textures(void) {
	enum { N = 256 };
	static uint32_t px[N * N];
	uint32_t s = 1337;

	// 1. 90s vertical walnut wood paneling with plank variation, fine grain & dark V-grooves
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			int plank = x / 32;
			int px_in = x % 32;
			float groove = (px_in == 0 || px_in == 31) ? 0.30f : (px_in == 1 || px_in == 30) ? 0.65f : 1.0f;
			float tone = 0.84f + 0.18f * sinf(plank * 2.7f + 0.9f);
			float knot = expf(-((px_in - 16) * (px_in - 16) + ((y + plank * 73) % 256 - 128) * ((y + plank * 73) % 256 - 128)) / 95.0f);
			float grain = 0.90f + 0.10f * sinf(y * 0.18f + sinf(x * 0.42f + plank * 1.9f) * 3.2f) - 0.14f * knot;
			s = s * 1664525u + 1013904223u;
			float fine = 0.97f + 0.06f * (((s >> 16) & 255) / 255.0f);
			float k = groove * tone * grain * fine;
			px[y * N + x] = pack_rgba((int)(112 * k), (int)(70 * k), (int)(40 * k));
		}
	}
	woodWallTex = gfx_tex_create(N, N, px, false);
	gfx_tex_repeat(woodWallTex);

	// 2. Rich furniture walnut grain (for TV console, VCR stand, shelves, speakers)
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			float grain = 0.86f + 0.14f * sinf(x * 0.22f + sinf(y * 0.09f) * 3.8f);
			s = s * 1664525u + 1013904223u;
			float n = 0.96f + 0.08f * (((s >> 16) & 255) / 255.0f);
			float k = grain * n;
			px[y * N + x] = pack_rgba((int)(96 * k), (int)(60 * k), (int)(36 * k));
		}
	}
	woodFurnTex = gfx_tex_create(N, N, px, false);
	gfx_tex_repeat(woodFurnTex);

	// 3. Plush basement carpet with subtle pile variation
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			s = s * 1664525u + 1013904223u;
			float n = ((s >> 16) & 255) / 255.0f;
			float weave = 0.94f + 0.06f * sinf(x * 0.8f) * sinf(y * 0.8f);
			float w = (0.86f + 0.22f * n) * weave;
			px[y * N + x] = pack_rgba((int)(84 * w), (int)(72 * w), (int)(62 * w));
		}
	}
	carpetTex = gfx_tex_create(N, N, px, false);
	gfx_tex_repeat(carpetTex);

	// 4. Cozy woven 90s Persian/geometric area rug
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			s = s * 1664525u + 1013904223u;
			float n = 0.90f + 0.16f * (((s >> 16) & 255) / 255.0f);
			int bx = x < N - 1 - x ? x : N - 1 - x;
			int by = y < N - 1 - y ? y : N - 1 - y;
			int d = bx < by ? bx : by;
			int r = 118, g = 42, b = 38;
			if (d < 8) { r = 184; g = 166; b = 132; }             // fringe edge
			else if (d < 22) { r = 34; g = 48; b = 60; }         // navy outer border
			else if (d < 30) { r = 178; g = 138; b = 78; }       // gold trim
			else if (d < 36) { r = 46; g = 68; b = 56; }         // forest inner line
			else {
				int dx = abs(x - 128), dy = abs(y - 128);
				if (dx + dy < 56) { r = 38; g = 54; b = 64; }    // center medallion
				else if (((x / 16) + (y / 16)) % 2 == 0) { r = 104; g = 36; b = 34; }
			}
			px[y * N + x] = pack_rgba((int)(r * n), (int)(g * n), (int)(b * n));
		}
	}
	rugTex = gfx_tex_create(N, N, px, false);

	// 5. Authentic 90s basement suspended acoustic drop-ceiling tiles
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			bool grid = (x % 128) < 4 || (y % 128) < 4;
			s = s * 1664525u + 1013904223u;
			float n = ((s >> 16) & 255) / 255.0f;
			if (grid) {
				px[y * N + x] = pack_rgba(148, 144, 136);
			} else {
				float pit = (n > 0.92f) ? 0.78f : (0.94f + 0.08f * n);
				px[y * N + x] = pack_rgba((int)(192 * pit), (int)(186 * pit), (int)(172 * pit));
			}
		}
	}
	ceilingTex = gfx_tex_create(N, N, px, false);
	gfx_tex_repeat(ceilingTex);

	// 6. Theater dark acoustic velvet
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			float rib = 0.82f + 0.18f * sinf(x * 0.55f);
			px[y * N + x] = pack_rgba((int)(50 * rib), (int)(20 * rib), (int)(26 * rib));
		}
	}
	velvetTex = gfx_tex_create(N, N, px, false);
	gfx_tex_repeat(velvetTex);

	// 7. Woven black speaker grille fabric
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			float mesh = ((x % 4 == 0) || (y % 4 == 0)) ? 0.65f : 1.0f;
			px[y * N + x] = pack_rgba((int)(34 * mesh), (int)(36 * mesh), (int)(40 * mesh));
		}
	}
	speakerTex = gfx_tex_create(N, N, px, false);
	gfx_tex_repeat(speakerTex);
}

unsigned room_wood_tex(void)    { return woodFurnTex; }
unsigned room_speaker_tex(void) { return speakerTex; }

#include "interior.inc"
void room_init(void) { make_textures();for(int j=0;j<2;j++){furnish(j);print_art(j);} }
void room_next(void) { curRoom = (curRoom + 1) % ROOM_COUNT; }
int room_current(void) { return curRoom; }
const char *room_name(void) { return curRoom == ROOM_BASEMENT_90S ? "90S BASEMENT" : "HOME THEATER"; }

static void draw_lamp(V3 base, float bright) {
	// Turned brass & walnut vintage floor lamp
	cyl(v3(base.x, 0.025f, base.z), v3(0.34f, 0.05f, 0.34f), 0x3b2c1e, 0);
	cyl(v3(base.x, 0.06f, base.z), v3(0.22f, 0.03f, 0.22f), 0x9c7b3e, 0);
	cyl(v3(base.x, 0.84f, base.z), v3(0.032f, 1.56f, 0.032f), 0x8a6b32, 0);
	cyl(v3(base.x, 1.48f, base.z), v3(0.06f, 0.05f, 0.06f), 0x9c7b3e, 0);
	// Warm glowing pleated lampshade
	gfx_draw(MESH_CONE, mtrs(v3(base.x, 1.68f, base.z), qident(), v3(0.48f, 0.36f, 0.48f)),
	         col(1.0f * bright, 0.84f * bright, 0.56f * bright, 1.0f), 0, NULL, 0.88f);
	cyl(v3(base.x,1.50f,base.z),v3(.484f,.016f,.484f),0x956436,.05f);
    cyl(v3(base.x,1.79f,base.z),v3(.135f,.011f,.135f),0x956436,.05f);
    // Top finial
	gfx_draw(MESH_SPHERE, mtrs(v3(base.x, 1.88f, base.z), qident(), v3(0.04f, 0.04f, 0.04f)), hexcol(0xb08a40, 1), 0, NULL, 0);
}

static void draw_tower_speaker(V3 base) {
	// Classic 90s wood-cabinet 3-way Hi-Fi floor speaker
	box(v3(base.x, 0.52f, base.z), v3(0.34f, 1.04f, 0.32f), 0x5c3c24, woodFurnTex, 0);
	// Dark plinth base
	box(v3(base.x, 0.025f, base.z), v3(0.36f, 0.05f, 0.34f), 0x181614, 0, 0);
	// Woven fabric grille on front
	box(v3(base.x, 0.54f, base.z + 0.162f), v3(0.30f, 0.92f, 0.015f), 0x26282c, speakerTex, 0);
	if(curRoom==0)for(int j=0;j<3;j++){
        float y=j==0?.855f:j==1?.633f:.331f;
        float w=j==0?.10f:j==1?.186f:.238f;
        for(int k=0;k<4;k++){
            float d=w*(k==0?1:k==1?.94f:k==2?.77f:.35f);
            gfx_draw(MESH_CYL,mtrs(v3(base.x,y,base.z+.175f+.005f*k),qaxis(v3(1,0,0),M_PI/2),v3(d,.007f,d)),
            hexcol(k==0?0x998270:k==1?0x141519:k==2?0x41434a:0x26282c,1),0,NULL,.025f);
        }
    }
    // Subtle chrome badge at bottom of grille
	box(v3(base.x, 0.12f, base.z + 0.172f), v3(0.07f, 0.022f, 0.006f), 0xb8bec6, 0, 0.15f);
}

static void draw_couch_and_table(float zBack, uint32_t leatherCol) {
	gfx_set_spec(.25f);
    gfx_draw(sofa[curRoom],mident(),hexcol(0xffffff,1),0,NULL,.01f);
    gfx_set_spec(.62f);
    // Low walnut side table next to couch with soda can & popcorn bowl
	box(v3(1.62f, 0.48f, zBack - 0.05f), v3(0.56f, 0.04f, 0.56f), 0x5c3c24, woodFurnTex, 0);
	box(v3(1.38f, 0.24f, zBack - 0.29f), v3(0.05f, 0.48f, 0.05f), 0x3b2618, 0, 0);
	box(v3(1.86f, 0.24f, zBack - 0.29f), v3(0.05f, 0.48f, 0.05f), 0x3b2618, 0, 0);
	box(v3(1.38f, 0.24f, zBack + 0.19f), v3(0.05f, 0.48f, 0.05f), 0x3b2618, 0, 0);
	box(v3(1.86f, 0.24f, zBack + 0.19f), v3(0.05f, 0.48f, 0.05f), 0x3b2618, 0, 0);
	// Popcorn bowl + soda can
	cyl(v3(1.56f, 0.56f, zBack - 0.06f), v3(0.22f, 0.12f, 0.22f), 0xd8d0c0, 0);
	gfx_draw(MESH_SPHERE, mtrs(v3(1.56f, 0.614f, zBack - 0.06f), qident(), v3(0.19f, 0.07f, 0.19f)), hexcol(0xf2dc94, 1), 0, NULL, 0.05f);
	cyl(v3(1.76f, 0.56f, zBack - 0.16f), v3(0.066f, 0.12f, 0.066f), 0xc82424, 0);
    for(int i=0;i<2;i++)cyl(v3(1.76f,.504f+.115f*i,zBack-.16f),v3(.067f,.006f,.067f),0xbabab5,0);
    cyl(v3(1.765f,.623f,zBack-.17f),v3(.018f,.002f,.018f),0x2a2929,0);
    for(int i=0;i<24;i++){
        float r=.089f*sqrtf((i+.5f)/24);
        gfx_draw(MESH_SPHERE,mtrs(v3(1.56f+r*cosf(2.4f*i),.657f-r*.32f,zBack-.06f+r*sinf(2.4f*i)),qident(),v3(.033f,.027f,.036f)),hexcol(i%3?0xe4c37e:0xf5e3aa,1),0,NULL,.02f);
    }
}

static void draw_basement_window(float x, float y, float z) {
	// High basement hopper window with night sky & horizontal blinds
	box(v3(x, y, z), v3(1.12f, 0.54f, 0.06f), 0x2c1b10, 0, 0);
	box(v3(x, y, z - 0.033f), v3(1.00f, 0.42f, 0.02f), 0x0b1224, 0, 0.25f);
	for (int i = -4; i <= 4; i++) {
		box(v3(x, y + i * 0.044f, z - 0.052f), v3(0.98f, 0.016f, 0.012f), 0xd8d2c4, 0, 0);
	}
}

static void draw_plant(V3 base) {
	cyl(v3(base.x, 0.18f, base.z), v3(0.28f, 0.36f, 0.28f), 0x9c4e32, 0);
	cyl(v3(base.x, 0.36f, base.z), v3(0.31f, 0.05f, 0.31f), 0xaa583a, 0);
	for (int i = 0; i < 7; i++) {
		float a = i * (float)M_PI * 2.0f / 7.0f;
		Q4 q = qmul(qaxis(v3(0, 1, 0), a), qaxis(v3(1, 0, 0), 0.55f));
		boxr(v3(base.x + sinf(a) * 0.14f, 0.52f + (i % 2) * 0.06f, base.z + cosf(a) * 0.14f), q, v3(0.09f, 0.36f, 0.02f), 0x2a5c32, 0, 0);
	}
}

void room_draw(float dimFactor) {
	float b = 1.0f - 0.68f * dimFactor;
	gfx_set_room(-3.3f, 3.3f, -2.8f, 3.2f, 2.75f);

	if (curRoom == ROOM_BASEMENT_90S) {
		V3 lp[4] = {
			v3(-2.72f, 1.68f, -2.28f),
			v3( 2.72f, 1.68f, -2.28f),
			v3( 0.00f, 2.55f,  0.15f),
			v3( 0.00f, 1.52f, -1.85f),
		};
		Col lc[4] = {
			col(1.60f * b, 1.14f * b, 0.66f * b, 1),
			col(1.60f * b, 1.14f * b, 0.66f * b, 1),
			col(0.88f * b, 0.80f * b, 0.68f * b, 1),
			col(0.32f + 0.52f * dimFactor, 0.40f + 0.50f * dimFactor, 0.56f + 0.52f * dimFactor, 1),
		};
		float lr[4] = { 4.8f, 4.8f, 5.4f, 4.4f };
		gfx_set_lights(4, lp, lc, lr);
        gfx_set_spec(.15f);
        gfx_draw(decor[curRoom],mident(),hexcol(0xffffff,1),0,NULL,0);

		// Plush Carpet & Woven Area Rug
		float uvFloor[4] = { 0, 0, 5, 5 };
		gfx_draw(MESH_QUAD, mtrs(v3(0, 0, 0.2f), qaxis(v3(1, 0, 0), -(float)M_PI / 2), v3(6.6f, 6.0f, 1)),
		         col(1, 1, 1, 1), carpetTex, uvFloor, 0);
		gfx_draw(MESH_QUAD, mtrs(v3(0, 0.004f, -0.25f), qaxis(v3(1, 0, 0), -(float)M_PI / 2), v3(3.7f, 2.9f, 1)),
		         col(1, 1, 1, 1), rugTex, NULL, 0);

		// Drop-ceiling acoustic tiles + warm recessed ceiling panel
		float uvCeil[4] = { 0, 0, 5, 5 };
		gfx_draw(MESH_QUAD, mtrs(v3(0, 2.75f, 0.2f), qaxis(v3(1, 0, 0), (float)M_PI / 2), v3(6.6f, 6.0f, 1)),
		         col(1, 1, 1, 1), ceilingTex, uvCeil, 0);
		box(v3(0, 2.735f, 0.15f), v3(0.72f, 0.02f, 0.72f), 0x423a32, 0, 0);
		box(v3(0, 2.728f, 0.15f), v3(0.64f, 0.015f, 0.64f), 0xfff0cc, 0, 0.72f * b);

		// 4 Walnut wood-paneled walls
		float uvWall[4] = { 0, 0, 4.5f, 1 };
		gfx_draw(MESH_QUAD, mtrs(v3(0, 1.375f, -2.80f), qident(), v3(6.6f, 2.75f, 1)), col(1, 1, 1, 1), woodWallTex, uvWall, 0);
		gfx_draw(MESH_QUAD, mtrs(v3(0, 1.375f,  3.20f), qaxis(v3(0, 1, 0), (float)M_PI), v3(6.6f, 2.75f, 1)), col(1, 1, 1, 1), woodWallTex, uvWall, 0);
		gfx_draw(MESH_QUAD, mtrs(v3(-3.30f, 1.375f, 0.2f), qaxis(v3(0, 1, 0), (float)M_PI / 2), v3(6.0f, 2.75f, 1)), col(1, 1, 1, 1), woodWallTex, uvWall, 0);
		gfx_draw(MESH_QUAD, mtrs(v3( 3.30f, 1.375f, 0.2f), qaxis(v3(0, 1, 0), -(float)M_PI / 2), v3(6.0f, 2.75f, 1)), col(1, 1, 1, 1), woodWallTex, uvWall, 0);

		// Baseboards, chair-rail molding, and crown molding
		box(v3(0, 0.07f, -2.78f), v3(6.6f, 0.14f, 0.04f), 0x26170c, 0, 0);
		box(v3(0, 2.69f, -2.78f), v3(6.6f, 0.12f, 0.06f), 0x26170c, 0, 0);
		box(v3(-3.28f, 0.07f, 0.2f), v3(0.04f, 0.14f, 6.0f), 0x26170c, 0, 0);
		box(v3( 3.28f, 0.07f, 0.2f), v3(0.04f, 0.14f, 6.0f), 0x26170c, 0, 0);
		box(v3(-3.28f, 0.96f, 0.2f), v3(0.035f, 0.05f, 6.0f), 0x2c1b0e, 0, 0);
		box(v3( 3.28f, 0.96f, 0.2f), v3(0.035f, 0.05f, 6.0f), 0x2c1b0e, 0, 0);
		box(v3(0, 0.07f, 3.18f), v3(6.6f, 0.14f, 0.04f), 0x26170c, 0, 0);

		// Stereo Hi-Fi Tower Speakers flanking the TV console
		draw_tower_speaker(v3(-1.58f, 0, -2.22f));
		draw_tower_speaker(v3( 1.58f, 0, -2.22f));

		// Vintage Floor Lamps & Potted Plant
		draw_lamp(v3(-2.72f, 0, -2.28f), 0.45f + 0.55f * b);
		draw_lamp(v3( 2.72f, 0, -2.28f), 0.45f + 0.55f * b);
		draw_plant(v3(-2.75f, 0, 2.45f));

		// High basement window on back wall
		draw_basement_window(0.0f, 2.15f, 3.16f);

		// Leather couch + side table with popcorn & soda
		draw_couch_and_table(1.65f, 0x4a2c1c);

		// Framed classic posters on side walls
		box(v3(-3.27f, 1.62f, 1.55f), v3(0.04f, 0.94f, 0.66f), 0x1a1410, 0, 0);
		box(v3(-3.25f, 1.62f, 1.55f), v3(0.02f, 0.84f, 0.56f), 0x8a2e24, 0, 0);
		box(v3( 3.27f, 1.62f, 1.55f), v3(0.04f, 0.94f, 0.66f), 0x1a1410, 0, 0);
		box(v3( 3.25f, 1.62f, 1.55f), v3(0.02f, 0.84f, 0.56f), 0x224868, 0, 0);
        for(int i=0;i<2;i++){
            int a=i*2-1;
            gfx_draw(MESH_QUAD,mtrs(v3(a*3.236f,1.62f,1.55f),qaxis(v3(0,1,0),-a*M_PI/2),v3(.56f,.84f,1)),hexcol(0xffffff,1),posters[i],NULL,.14f);
        }
	} else {
		// Midnight Home Theater
		V3 lp[4] = {
			v3(-3.00f, 1.85f, -0.80f),
			v3( 3.00f, 1.85f, -0.80f),
			v3( 0.00f, 2.55f,  0.40f),
			v3( 0.00f, 1.52f, -1.85f),
		};
		float tb = 0.25f + 0.55f * b;
		Col lc[4] = {
			col(1.10f * tb, 0.72f * tb, 0.35f * tb, 1),
			col(1.10f * tb, 0.72f * tb, 0.35f * tb, 1),
			col(0.35f * tb, 0.35f * tb, 0.45f * tb, 1),
			col(0.45f + 0.45f * dimFactor, 0.50f + 0.45f * dimFactor, 0.65f + 0.45f * dimFactor, 1),
		};
		float lr[4] = { 4.0f, 4.0f, 5.0f, 4.8f };
		gfx_set_lights(4, lp, lc, lr);
        gfx_set_spec(.15f);
        gfx_draw(decor[curRoom],mident(),hexcol(0xffffff,1),0,NULL,0);

		box(v3(0, -0.02f, 0.2f), v3(6.6f, 0.04f, 6.0f), 0x161418, 0, 0);
		box(v3(0, 2.77f, 0.2f), v3(6.6f, 0.04f, 6.0f), 0x0e0d12, 0, 0);

		float uvW[4] = { 0, 0, 6, 1 };
		gfx_draw(MESH_QUAD, mtrs(v3(0, 1.375f, -2.80f), qident(), v3(6.6f, 2.75f, 1)), col(0.65f, 0.65f, 0.70f, 1), velvetTex, uvW, 0);
		gfx_draw(MESH_QUAD, mtrs(v3(0, 1.375f,  3.20f), qaxis(v3(0, 1, 0), (float)M_PI), v3(6.6f, 2.75f, 1)), col(0.65f, 0.65f, 0.70f, 1), velvetTex, uvW, 0);
		gfx_draw(MESH_QUAD, mtrs(v3(-3.30f, 1.375f, 0.2f), qaxis(v3(0, 1, 0), (float)M_PI / 2), v3(6.0f, 2.75f, 1)), col(0.65f, 0.65f, 0.70f, 1), velvetTex, uvW, 0);
		gfx_draw(MESH_QUAD, mtrs(v3( 3.30f, 1.375f, 0.2f), qaxis(v3(0, 1, 0), -(float)M_PI / 2), v3(6.0f, 2.75f, 1)), col(0.65f, 0.65f, 0.70f, 1), velvetTex, uvW, 0);

		box(v3(-3.24f, 1.85f, -0.80f), v3(0.08f, 0.26f, 0.14f), 0xd4a450, 0, 0.75f * tb);
		box(v3( 3.24f, 1.85f, -0.80f), v3(0.08f, 0.26f, 0.14f), 0xd4a450, 0, 0.75f * tb);
		box(v3(-1.98f, 1.40f, -2.70f), v3(0.58f, 2.70f, 0.12f), 0x4a1018, velvetTex, 0);
		box(v3( 1.98f, 1.40f, -2.70f), v3(0.58f, 2.70f, 0.12f), 0x4a1018, velvetTex, 0);

		draw_tower_speaker(v3(-1.58f, 0, -2.22f));
		draw_tower_speaker(v3( 1.58f, 0, -2.22f));
		draw_couch_and_table(1.65f, 0x241218);
        for(int a=-1;a<=1;a+=2){
            box(v3(a*3.03f,2.54f,.2f),v3(.034f,.016f,5.96f),0xf9b668,0,.72f*tb);
            box(v3(a*3.03f,.24f,.2f),v3(.03f,.018f,5.96f),0xffb564,0,.81f*tb);
            for(int i=0;i<3;i++){
                float z=-1.74f+1.77f*i;
                box(v3(a*3.176f,1.63f,z),v3(.114f,.74f,.152f),0x302725,0,.02f);
                box(v3(a*3.106f,1.63f,z),v3(.036f,.586f,.062f),0xffcf82,0,.83f*tb);
            }
        }
        box(v3(0,2.53f,-2.55f),v3(6.22f,.015f,.038f),0xe2a755,0,.76f*tb);
        gfx_draw(MESH_CYL,mtrs(v3(0,2.48f,2.34f),qaxis(v3(1,0,0),M_PI/2),v3(.127f,.08f,.127f)),hexcol(0x476387,1),0,NULL,.3f+.5f*dimFactor);
	}
}
