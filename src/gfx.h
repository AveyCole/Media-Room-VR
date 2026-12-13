// Giant FM-1: the renderer. A handful of meshes (box, cylinder, quad, sphere) drawn with one lit shader.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "vmath.h"

enum { MESH_BOX, MESH_CYL, MESH_QUAD, MESH_SPHERE, MESH_CONE, MESH_COUNT };   // (cone: along y, base radius 0.5 at y -0.5, tip at +0.5)

typedef struct { float r, g, b, a; } Col;
static inline Col col(float r, float g, float b, float a) { Col c = { r, g, b, a }; return c; }
// a colour from 0xRRGGBB (sRGB) into linear
Col hexcol(uint32_t rgb, float a);

bool gfx_init(void);
unsigned gfx_tex_create(int w, int h, const uint32_t *rgba, bool nearest);   // rgba: 0xAABBGGRR (bytes R,G,B,A), sRGB
void gfx_tex_repeat(unsigned tex);
void gfx_tex_update(unsigned tex, int w, int h, const uint32_t *rgba);

void gfx_begin_eye(M4 proj, M4 view, V3 eyePos);
V3 gfx_eye(void);   // where the eye being drawn is
// draws a mesh. tex = 0: plain colour. uv: x0, y0, x1, y1 of the texture used on a quad. emit: 0 lit .. 1 unlit glow
void gfx_draw(int mesh, M4 model, Col c, unsigned tex, const float *uv, float emit);
void gfx_set_encode(bool on);
// the room's lamps (up to 8: where, colour times strength, reach in metres) and its box (x0, x1, z0, z1, ceiling),
// for the darkening into corners, along the floor and under the ceiling
#define GFX_LIGHTS 8
void gfx_room_level(float level);
void gfx_set_lights(int n, const V3 *pos, const Col *colour, const float *reach);
// a mesh of one's own: position, normal, uv, colour (rgb, linear) and, in the colour's alpha, the length of fur
// growing there in metres (0: bare). Returns its number, for gfx_draw / gfx_draw_fur.
typedef struct { float p[3], n[3], t[2], c[4]; } GfxVtx;
int gfx_mesh_create(const GfxVtx *v, int nv, const uint32_t *idx, int ni);
// fur on such a mesh: the bare skin, then shells of strands out to each vertex's fur length. density: strands per
// metre / 256 across the strand map; comb: which way the coat lies (mesh space, metres per metre of fur); droop: how much it sags
void gfx_draw_fur(int mesh, M4 model, int shells, float density, V3 comb, float droop, float lift);   // lift: a little self-light (0..1)
void gfx_set_spec(float s);   // the shine on what is drawn next (1: as usual, 0: matte, for fur); reset each eye
void gfx_set_cull(bool on);   // enable/disable back-face culling (disabled for double-sided GLB environments)
void gfx_set_room(float x0, float x1, float z0, float z1, float h);   // gamma-encode the output (for a target that isn't sRGB)
// for the library: part of a texture replaced (then its mipmaps made again), part of a gfx_mesh_create mesh's vertices
void gfx_tex_sub(unsigned tex, int x, int y, int w, int h, const uint32_t *rgba);
void gfx_tex_mipmap(unsigned tex);
void gfx_mesh_sub(int mesh, int first, const GfxVtx *v, int n);
void gfx_tex_destroy(unsigned tex);
unsigned gfx_oes_tex_create(void);
void gfx_draw_tv_oes(M4 model, unsigned oesTex, float crtScan, float timeSec, float videoAspect, float screenAspect);
