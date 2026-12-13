// Giant FM-1: the renderer
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <android/log.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "GiantFM1", __VA_ARGS__)

typedef struct { float p[3], n[3], t[2]; } Vtx;
typedef struct { GLuint vao, vbo, ibo; int count; GLenum itype; } Mesh;
#define MAX_MESHES (MESH_COUNT + 160)
static Mesh meshes[MAX_MESHES];
static int nMeshes = MESH_COUNT;
static GLint uShell, uComb, uFurTex; static GLuint furTex;
static GLint uLP, uLC, uNL, uRoom, uRoomH, uSpec;
void gfx_set_spec(float s) { glUniform1f(uSpec, s); }
static bool cullOn = true;
void gfx_set_cull(bool on) { cullOn = on; if (on) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); }
static float lp[GFX_LIGHTS * 4], lc[GFX_LIGHTS * 3], room[5];
static int nLights;

static GLuint prog;
static GLint uLevel, uMVP, uModel, uColor, uEmit, uUseTex, uUV, uEye, uTex, uEncode;
static int encodeOut;
void gfx_set_encode(bool on) { encodeOut = on; }
static M4 P, V, PV;
static V3 eye;
V3 gfx_eye(void) { return eye; }

Col hexcol(uint32_t rgb, float a) {
	float c[3];
	for (int i = 0; i < 3; i++) {
		float s = ((rgb >> (16 - 8 * i)) & 255) / 255.0f;
		c[i] = s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f);
	}
	return col(c[0], c[1], c[2], a);
}

static const char *VS =
	"#version 300 es\n"
	"layout(location=0) in vec3 aPos; layout(location=1) in vec3 aNrm; layout(location=2) in vec2 aUV; layout(location=3) in vec4 aCol;\n"
	"uniform mat4 uMVP, uModel; uniform vec4 uUV; uniform vec4 uShell; uniform vec3 uComb;\n"
	"out vec3 vN; out vec3 vW; out vec2 vT; out vec4 vC; out vec3 vO; out vec3 vNo;\n"
	"void main(){ float t = uShell.y, L = aCol.a * uShell.x;\n"
	// a shell: pushed out along the normal by the fur's length, combed back and drooping more toward the tips
	"  vec3 p = aPos + (aNrm*t + uComb*t*t + vec3(0.0, -uShell.z, 0.0)*t*t) * L;\n"
	"  vec4 w = uModel*vec4(p,1.0); vW = w.xyz; vN = normalize(mat3(uModel)*aNrm); vNo = aNrm; vO = aPos; vC = aCol;\n"
	"  vT = mix(uUV.xy, uUV.zw, aUV); gl_Position = uMVP*vec4(p,1.0); }\n";
static const char *FS =
	"#version 300 es\n"
	"precision mediump float;\n"
	"in vec3 vN; in vec3 vW; in vec2 vT; in vec4 vC; in highp vec3 vO; in vec3 vNo; out vec4 o;\n"
	"uniform highp vec4 uShell; uniform sampler2D uFurTex;\n"
	"uniform float uLevel; uniform vec4 uColor; uniform float uEmit; uniform int uUseTex; uniform sampler2D uTex; uniform vec3 uEye; uniform int uEncode;\n"
	"uniform highp vec4 uLP[8]; uniform highp vec3 uLC[8]; uniform int uNL; uniform vec4 uRoom; uniform float uRoomH; uniform float uSpec;\n"
	"void main(){\n"
	"  vec4 c = uColor; if (uUseTex==1) c *= texture(uTex, vT);\n"
	"  c.rgb *= vC.rgb;\n"
	"  float fs = 1.0;\n"
	"  if (uShell.w > 0.5) {\n"   // fur: each strand a cell of the strand map, taken from the three sides (no seams to show)
	"    vec3 b = pow(abs(normalize(vNo)), vec3(4.0)); b /= b.x + b.y + b.z;\n"
	"    vec3 q = vO * uShell.w;\n"
	"    float h = texture(uFurTex, q.yz).r*b.x + texture(uFurTex, q.zx).r*b.y + texture(uFurTex, q.xy).r*b.z;\n"
	"    float t = uShell.y;\n"
	"    if (t > 0.0 && (vC.a < 0.0005 || h < t)) discard;\n"
	"    fs = mix(0.62, 1.10, t) * (0.85 + 0.3*h);\n"   // dark down in the coat, the tips catching the light
	"  }\n"
	"  if (c.a < 0.02) discard;\n"
	"  vec3 n = normalize(vN);\n"
	"  vec3 L1 = normalize(vec3(-0.25, 0.9, 0.35));\n"            // the fan's lamps overhead, warm
	"  vec3 L2 = normalize(vec3(1.0, 0.3, 0.25));\n"              // the window and the CRT, cool
	"  float d1 = max(dot(n,L1),0.0), d2 = max(dot(n,L2),0.0);\n"
	"  vec3 amb = mix(vec3(0.10,0.075,0.05), vec3(0.17,0.13,0.09), n.y*0.5+0.5);\n"
	"  vec3 v = normalize(uEye - vW); vec3 h = normalize(L1 + v);\n"
	"  float sp = pow(clamp(dot(n,h),0.0,1.0), 48.0) * 0.14;\n"
	"  vec3 pl = vec3(0.0);\n"
	"  for (int i = 0; i < 8; i++) { if (i >= uNL) break;\n"
	"    vec3 d = uLP[i].xyz - vW; float r = length(d); vec3 l = d / max(r, 1e-4);\n"
	"    float k = r / uLP[i].w; float fall = 1.0 / (1.0 + 4.0*k*k) * clamp(1.5 - k, 0.0, 1.0);\n"
	"    pl += uLC[i] * fall * (max(dot(n,l),0.0)*0.85 + 0.15); }\n"
	"  float ao = 1.0;\n"
	"  if (uRoomH > 0.0) {\n"
	"    float dx = min(vW.x - uRoom.x, uRoom.y - vW.x), dz = min(vW.z - uRoom.z, uRoom.w - vW.z);\n"
	"    ao *= 1.0 - 0.45*exp(-max(vW.y,0.0)*5.0);\n"
	"    ao *= 1.0 - 0.30*exp(-max(uRoomH - vW.y,0.0)*5.0);\n"
	"    ao *= 1.0 - 0.40*exp(-max(dx + dz, 0.0)*3.0);\n"
	"    ao = clamp(ao, 0.3, 1.0); }\n"
	"  float wrap = uShell.w > 0.5 ? 0.45 : 0.0; d1 = max((dot(n,L1)+wrap)/(1.0+wrap),0.0);\n"
	"  vec3 lit = fs * c.rgb * ((amb + d1*vec3(0.45,0.37,0.26) + d2*vec3(0.10,0.13,0.19)) * ao + pl * mix(1.0, ao, 0.6)) + sp * uSpec;\n"
    "  if(vW.y<.018){ vec2 dd=vW.xz-vec2(0.,1.65); vec2 e=max(abs(dd)-vec2(1.05,.34),0.); lit*=1.-.74*exp(-18.*dot(e,e));\n"
    "    vec2 rack=max(abs(vW.xz-vec2(0.,-2.0))-vec2(1.2,.28),0.);lit*=1.-.82*exp(-12.*dot(rack,rack));}\n"
	"  float fog = clamp((length(uEye - vW) - 12.0) / 30.0, 0.0, 0.85);\n"
	"  vec3 col = mix(lit*uLevel, c.rgb, uEmit);\n"
	"  col = mix(col, vec3(0.05,0.03,0.07), fog*(1.0-uEmit*0.7));\n"
	"  if (uEncode==1) col = pow(max(col, vec3(0.0)), vec3(1.0/2.2));\n"   // (a plain, non-sRGB target: the preview)
	"  o = vec4(col, c.a);\n"
	"}\n";

static GLuint compile(GLenum type, const char *src) {
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) { char b[1024]; glGetShaderInfoLog(s, sizeof b, NULL, b); LOG("shader: %s", b); }
	return s;
}

static void upload(Mesh *m, const Vtx *v, int nv, const uint16_t *idx, int ni) {
	glGenVertexArrays(1, &m->vao); glBindVertexArray(m->vao);
	glGenBuffers(1, &m->vbo); glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
	glBufferData(GL_ARRAY_BUFFER, nv * (GLsizeiptr)sizeof(Vtx), v, GL_STATIC_DRAW);
	glGenBuffers(1, &m->ibo); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, ni * 2, idx, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)0);
	glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)12);
	glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)24);
	glBindVertexArray(0);
	m->count = ni; m->itype = GL_UNSIGNED_SHORT;
}

// a unit box (-0.5..0.5), each face its own normal; the uv runs 0..1 on each face
static void make_box(void) {
	static const float N[6][3] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
	Vtx v[24]; uint16_t idx[36]; int nv = 0, ni = 0;
	for (int f = 0; f < 6; f++) {
		V3 n = v3(N[f][0], N[f][1], N[f][2]);
		V3 a = fabsf(n.y) > 0.5f ? v3(1, 0, 0) : v3(0, 1, 0);
		V3 u = vcross(a, n), w = vcross(n, u);
		for (int k = 0; k < 4; k++) {
			float su = (k == 1 || k == 2) ? 0.5f : -0.5f, sv = (k >= 2) ? 0.5f : -0.5f;
			V3 p = vadd(vadd(vmul(n, 0.5f), vmul(u, su)), vmul(w, sv));
			Vtx *x = &v[nv + k];
			x->p[0] = p.x; x->p[1] = p.y; x->p[2] = p.z;
			x->n[0] = n.x; x->n[1] = n.y; x->n[2] = n.z;
			x->t[0] = su + 0.5f; x->t[1] = 0.5f - sv;
		}
		uint16_t b = (uint16_t)nv;
		uint16_t q[6] = { b, (uint16_t)(b + 1), (uint16_t)(b + 2), b, (uint16_t)(b + 2), (uint16_t)(b + 3) };
		// keep the winding counter-clockwise seen from outside
		V3 p0 = v3(v[b].p[0], v[b].p[1], v[b].p[2]), p1 = v3(v[b + 1].p[0], v[b + 1].p[1], v[b + 1].p[2]), p2 = v3(v[b + 2].p[0], v[b + 2].p[1], v[b + 2].p[2]);
		if (vdot(vcross(vsub(p1, p0), vsub(p2, p0)), n) < 0) { q[1] = (uint16_t)(b + 2); q[2] = (uint16_t)(b + 1); q[4] = (uint16_t)(b + 3); q[5] = (uint16_t)(b + 2); }
		memcpy(idx + ni, q, sizeof q); ni += 6; nv += 4;
	}
	upload(&meshes[MESH_BOX], v, nv, idx, ni);
}
// a cylinder along y, radius 0.5, height 1 (centred), with caps
static void make_cyl(void) {
	enum { S = 32 };
	Vtx v[S * 4 + 2]; uint16_t idx[S * 12]; int nv = 0, ni = 0;
	for (int i = 0; i < S; i++) {
		float a = 2 * (float)M_PI * i / S, c = cosf(a), s = sinf(a);
		for (int k = 0; k < 2; k++) {   // the side
			Vtx *x = &v[nv++];
			x->p[0] = c * 0.5f; x->p[1] = k ? 0.5f : -0.5f; x->p[2] = s * 0.5f;
			x->n[0] = c; x->n[1] = 0; x->n[2] = s; x->t[0] = (float)i / S; x->t[1] = (float)k;
		}
	}
	int capTop = nv;
	for (int i = 0; i < S; i++) {
		float a = 2 * (float)M_PI * i / S, c = cosf(a), s = sinf(a);
		Vtx *x = &v[nv++];
		x->p[0] = c * 0.5f; x->p[1] = 0.5f; x->p[2] = s * 0.5f; x->n[0] = 0; x->n[1] = 1; x->n[2] = 0; x->t[0] = c * 0.5f + 0.5f; x->t[1] = s * 0.5f + 0.5f;
	}
	int capBot = nv;
	for (int i = 0; i < S; i++) {
		float a = 2 * (float)M_PI * i / S, c = cosf(a), s = sinf(a);
		Vtx *x = &v[nv++];
		x->p[0] = c * 0.5f; x->p[1] = -0.5f; x->p[2] = s * 0.5f; x->n[0] = 0; x->n[1] = -1; x->n[2] = 0; x->t[0] = 0; x->t[1] = 0;
	}
	int ct = nv; { Vtx *x = &v[nv++]; memset(x, 0, sizeof *x); x->p[1] = 0.5f; x->n[1] = 1; x->t[0] = x->t[1] = 0.5f; }
	int cb = nv; { Vtx *x = &v[nv++]; memset(x, 0, sizeof *x); x->p[1] = -0.5f; x->n[1] = -1; }
	for (int i = 0; i < S; i++) {
		int j = (i + 1) % S;
		uint16_t a0 = (uint16_t)(i * 2), a1 = (uint16_t)(i * 2 + 1), b0 = (uint16_t)(j * 2), b1 = (uint16_t)(j * 2 + 1);
		uint16_t q[6] = { a0, a1, b1, a0, b1, b0 };
		memcpy(idx + ni, q, sizeof q); ni += 6;
		idx[ni++] = (uint16_t)ct; idx[ni++] = (uint16_t)(capTop + j); idx[ni++] = (uint16_t)(capTop + i);
		idx[ni++] = (uint16_t)cb; idx[ni++] = (uint16_t)(capBot + i); idx[ni++] = (uint16_t)(capBot + j);
	}
	upload(&meshes[MESH_CYL], v, nv, idx, ni);
}
// a quad in the xy plane (-0.5..0.5), facing +z
static void make_quad(void) {
	Vtx v[4] = {
		{ { -0.5f, -0.5f, 0 }, { 0, 0, 1 }, { 0, 1 } }, { { 0.5f, -0.5f, 0 }, { 0, 0, 1 }, { 1, 1 } },
		{ { 0.5f, 0.5f, 0 }, { 0, 0, 1 }, { 1, 0 } }, { { -0.5f, 0.5f, 0 }, { 0, 0, 1 }, { 0, 0 } },
	};
	uint16_t idx[6] = { 0, 1, 2, 0, 2, 3 };
	upload(&meshes[MESH_QUAD], v, 4, idx, 6);
}
// a cone along y: base radius 0.5 at y -0.5, the tip at +0.5
static void make_cone(void) {
	enum { S = 24 };
	Vtx v[S * 2 + S + 1]; uint16_t idx[S * 6]; int nv = 0, ni = 0;
	for (int i = 0; i < S; i++) {
		float a = 2 * (float)M_PI * (i + 0.5f) / S, a0 = 2 * (float)M_PI * i / S, l = sqrtf(1 + 0.25f);
		Vtx *x = &v[nv++];   // the base edge
		x->p[0] = cosf(a0) * 0.5f; x->p[1] = -0.5f; x->p[2] = sinf(a0) * 0.5f;
		x->n[0] = cosf(a0) / l; x->n[1] = 0.5f / l; x->n[2] = sinf(a0) / l; x->t[0] = (float)i / S; x->t[1] = 1;
		x = &v[nv++];        // the tip (one per side face, for its own normal)
		x->p[0] = 0; x->p[1] = 0.5f; x->p[2] = 0;
		x->n[0] = cosf(a) / l; x->n[1] = 0.5f / l; x->n[2] = sinf(a) / l; x->t[0] = (i + 0.5f) / S; x->t[1] = 0;
	}
	int cap = nv;
	for (int i = 0; i < S; i++) {
		float a = 2 * (float)M_PI * i / S;
		Vtx *x = &v[nv++];
		x->p[0] = cosf(a) * 0.5f; x->p[1] = -0.5f; x->p[2] = sinf(a) * 0.5f; x->n[0] = 0; x->n[1] = -1; x->n[2] = 0; x->t[0] = x->t[1] = 0;
	}
	int cb = nv; { Vtx *x = &v[nv++]; memset(x, 0, sizeof *x); x->p[1] = -0.5f; x->n[1] = -1; }
	for (int i = 0; i < S; i++) {
		int j = (i + 1) % S;
		idx[ni++] = (uint16_t)(i * 2); idx[ni++] = (uint16_t)(i * 2 + 1); idx[ni++] = (uint16_t)(j * 2);
		idx[ni++] = (uint16_t)cb; idx[ni++] = (uint16_t)(cap + i); idx[ni++] = (uint16_t)(cap + j);
	}
	upload(&meshes[MESH_CONE], v, nv, idx, ni);
}
static void make_sphere(void) {
	enum { R = 12, S = 18 };
	static Vtx v[(R + 1) * (S + 1)]; static uint16_t idx[R * S * 6]; int nv = 0, ni = 0;
	for (int r = 0; r <= R; r++) for (int s = 0; s <= S; s++) {
		float th = (float)M_PI * r / R, ph = 2 * (float)M_PI * s / S;
		V3 n = v3(sinf(th) * cosf(ph), cosf(th), sinf(th) * sinf(ph));
		Vtx *x = &v[nv++];
		x->p[0] = n.x * 0.5f; x->p[1] = n.y * 0.5f; x->p[2] = n.z * 0.5f; x->n[0] = n.x; x->n[1] = n.y; x->n[2] = n.z;
		x->t[0] = (float)s / S; x->t[1] = (float)r / R;
	}
	for (int r = 0; r < R; r++) for (int s = 0; s < S; s++) {
		uint16_t a = (uint16_t)(r * (S + 1) + s), b = (uint16_t)(a + S + 1);
		uint16_t q[6] = { a, (uint16_t)(a + 1), b, b, (uint16_t)(a + 1), (uint16_t)(b + 1) };
		memcpy(idx + ni, q, sizeof q); ni += 6;
	}
	upload(&meshes[MESH_SPHERE], v, nv, idx, ni);
}

bool gfx_init(void) {
	GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
	prog = glCreateProgram();
	glAttachShader(prog, vs); glAttachShader(prog, fs); glLinkProgram(prog);
	GLint ok; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) { char b[1024]; glGetProgramInfoLog(prog, sizeof b, NULL, b); LOG("link: %s", b); return false; }
	uMVP = glGetUniformLocation(prog, "uMVP"); uModel = glGetUniformLocation(prog, "uModel");
	uColor = glGetUniformLocation(prog, "uColor"); uEmit = glGetUniformLocation(prog, "uEmit");
	uUseTex = glGetUniformLocation(prog, "uUseTex"); uUV = glGetUniformLocation(prog, "uUV");
	uLevel = glGetUniformLocation(prog,"uLevel"); uEye = glGetUniformLocation(prog, "uEye"); uTex = glGetUniformLocation(prog, "uTex"); uEncode = glGetUniformLocation(prog, "uEncode");
	make_box(); make_cyl(); make_quad(); make_sphere(); make_cone();
	uShell = glGetUniformLocation(prog, "uShell"); uComb = glGetUniformLocation(prog, "uComb"); uFurTex = glGetUniformLocation(prog, "uFurTex");
	{   // the strand map: one strand per texel, each its own length, in clumps the way long fur lies
		enum { N = 256 }; static uint8_t px[N * N]; uint32_t s = 99;
		for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
			s = s * 1664525u + 1013904223u;
			float r = (s >> 8 & 0xffff) / 65535.0f;
			float clump = 0.5f + 0.25f * sinf(x * 0.21f + 2.0f * sinf(y * 0.13f)) + 0.25f * sinf(y * 0.17f + 1.5f * sinf(x * 0.09f));
			float h = r < 0.12f ? 0 : powf(r, 0.6f) * (0.65f + 0.35f * clump);
			px[y * N + x] = (uint8_t)(h > 1 ? 255 : h * 255);
		}
		glGenTextures(1, &furTex); glBindTexture(GL_TEXTURE_2D, furTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, N, N, 0, GL_RED, GL_UNSIGNED_BYTE, px);
		glGenerateMipmap(GL_TEXTURE_2D);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	}
	uLP = glGetUniformLocation(prog, "uLP"); uLC = glGetUniformLocation(prog, "uLC"); uNL = glGetUniformLocation(prog, "uNL");
	uRoom = glGetUniformLocation(prog, "uRoom"); uRoomH = glGetUniformLocation(prog, "uRoomH"); uSpec = glGetUniformLocation(prog, "uSpec");
	return true;
}

unsigned gfx_tex_create(int w, int h, const uint32_t *rgba, bool nearest) {
	GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	if (nearest) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	} else {
		glGenerateMipmap(GL_TEXTURE_2D);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	}
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}
void gfx_tex_repeat(unsigned tex) {
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}
void gfx_tex_update(unsigned tex, int w, int h, const uint32_t *rgba) {
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

void gfx_room_level(float level){glUniform1f(uLevel,level);}
void gfx_set_lights(int n, const V3 *pos, const Col *colour, const float *reach) {
	if (n > GFX_LIGHTS) n = GFX_LIGHTS;
	for (int i = 0; i < n; i++) {
		lp[i * 4] = pos[i].x; lp[i * 4 + 1] = pos[i].y; lp[i * 4 + 2] = pos[i].z; lp[i * 4 + 3] = reach[i];
		lc[i * 3] = colour[i].r; lc[i * 3 + 1] = colour[i].g; lc[i * 3 + 2] = colour[i].b;
	}
	nLights = n;
    glUniform4fv(uLP,GFX_LIGHTS,lp);glUniform3fv(uLC,GFX_LIGHTS,lc);glUniform1i(uNL,nLights);
    glUniform4f(uRoom,room[0],room[1],room[2],room[3]);glUniform1f(uRoomH,room[4]);
}
void gfx_set_room(float x0, float x1, float z0, float z1, float h) { room[0] = x0; room[1] = x1; room[2] = z0; room[3] = z1; room[4] = h; }
void gfx_begin_eye(M4 proj, M4 view, V3 eyePos) {
	P = proj; V = view; PV = mmul(P, V); eye = eyePos;
	glUseProgram(prog);
	glUniform3f(uEye, eye.x, eye.y, eye.z);
	glUniform1i(uTex, 0); glUniform1i(uFurTex, 1);
	glUniform4f(uShell, 0, 0, 0, 0); glUniform3f(uComb, 0, 0, 0); glVertexAttrib4f(3, 1, 1, 1, 0);
	glUniform1i(uEncode, encodeOut);
    gfx_room_level(1);
	glUniform4fv(uLP, GFX_LIGHTS, lp); glUniform3fv(uLC, GFX_LIGHTS, lc); glUniform1i(uNL, nLights);
	glUniform4f(uRoom, room[0], room[1], room[2], room[3]); glUniform1f(uRoomH, room[4]); glUniform1f(uSpec, 1.0f);
	glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
	glEnable(GL_CULL_FACE); glCullFace(GL_BACK);
	glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void gfx_draw(int mesh, M4 model, Col c, unsigned tex, const float *uv, float emit) {
	M4 mvp = mmul(PV, model);
	glUniformMatrix4fv(uMVP, 1, GL_FALSE, mvp.m);
	glUniformMatrix4fv(uModel, 1, GL_FALSE, model.m);
	glUniform4f(uColor, c.r, c.g, c.b, c.a);
	glUniform1f(uEmit, emit);
	glUniform1i(uUseTex, tex ? 1 : 0);
	if (uv) glUniform4f(uUV, uv[0], uv[1], uv[2], uv[3]); else glUniform4f(uUV, 0, 0, 1, 1);
	if (tex) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tex); }
	if (mesh == MESH_QUAD) glDisable(GL_CULL_FACE);
	const Mesh *m = &meshes[mesh];
	glBindVertexArray(m->vao);
	glDrawElements(GL_TRIANGLES, m->count, m->itype, 0);
	if (mesh == MESH_QUAD && cullOn) glEnable(GL_CULL_FACE);
}

int gfx_mesh_create(const GfxVtx *v, int nv, const uint32_t *idx, int ni) {
	if (nMeshes >= MAX_MESHES) return -1;
	Mesh *m = &meshes[nMeshes];
	glGenVertexArrays(1, &m->vao); glBindVertexArray(m->vao);
	glGenBuffers(1, &m->vbo); glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
	glBufferData(GL_ARRAY_BUFFER, nv * (GLsizeiptr)sizeof(GfxVtx), v, GL_STATIC_DRAW);
	glGenBuffers(1, &m->ibo); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, ni * 4, idx, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GfxVtx), (void *)0);
	glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GfxVtx), (void *)12);
	glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GfxVtx), (void *)24);
	glEnableVertexAttribArray(3); glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(GfxVtx), (void *)32);
	glBindVertexArray(0);
	m->count = ni; m->itype = GL_UNSIGNED_INT;
	return nMeshes++;
}

void gfx_draw_fur(int mesh, M4 model, int shells, float density, V3 comb, float droop, float lift) {
	glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, furTex); glActiveTexture(GL_TEXTURE0);
	glUniform3f(uComb, comb.x, comb.y, comb.z);
	glDisable(GL_CULL_FACE);   // (the sculpted meshes do not promise which way their faces wind)
	for (int i = 0; i <= shells; i++) {
		glUniform4f(uShell, 1.0f, (float)i / shells, droop, density);
		gfx_draw(mesh, model, col(1, 1, 1, 1), 0, NULL, lift);
	}
	glUniform4f(uShell, 0, 0, 0, 0); glUniform3f(uComb, 0, 0, 0);
	glEnable(GL_CULL_FACE);
}

// ---------------------------------------------------------------- for the library: textures and meshes that change
void gfx_tex_sub(unsigned tex, int x, int y, int w, int h, const uint32_t *rgba) {
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}
void gfx_tex_mipmap(unsigned tex) { glBindTexture(GL_TEXTURE_2D, tex); glGenerateMipmap(GL_TEXTURE_2D); }
static GLuint oesProg;
static GLint oMvp, oTex, oCrt, oTime, oFit;

static const char *OES_VS =
	"#version 300 es\n"
	"layout(location=0) in vec3 aP;\n"
	"layout(location=2) in vec2 aT;\n"
	"uniform mat4 uMvp;\n"
	"out vec2 vT;\n"
	"void main(){ vT = aT; gl_Position = uMvp * vec4(aP, 1.0); }\n";

static const char *OES_FS =
	"#version 300 es\n"
	"#extension GL_OES_EGL_image_external_essl3 : require\n"
	"precision mediump float;\n"
	"uniform samplerExternalOES uTex;\n"
	"uniform float uCrt, uTime;\n"
	"uniform vec4 uFit;\n" // xy = scale, zw = offset
	"in vec2 vT;\n"
	"out vec4 oC;\n"
	"void main(){\n"
	"  vec2 uv = vT * uFit.xy + uFit.zw;\n"
	"  if(uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0){\n"
	"    oC = vec4(0.004, 0.004, 0.006, 1.0);\n"
	"    return;\n"
	"  }\n"
	"  vec3 c = texture(uTex, uv).rgb;\n"
	"  c = pow(max(c, 0.0), vec3(2.2));\n" // sRGB video -> linear swapchain
	"  if(uCrt > 0.01){\n"
	"    float scan = 1.0 - uCrt * 0.14 * (0.5 + 0.5 * sin(vT.y * 480.0 * 3.14159));\n"
	"    vec2 d = vT - 0.5;\n"
	"    float vig = 1.0 - uCrt * 0.35 * dot(d, d);\n"
	"    c *= scan * vig;\n"
	"  }\n"
	"  oC = vec4(c, 1.0);\n"
	"}\n";

void gfx_tex_destroy(unsigned tex) {
	if (tex) { GLuint t = tex; glDeleteTextures(1, &t); }
}

unsigned gfx_oes_tex_create(void) {
	GLuint t = 0;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_EXTERNAL_OES, t);
	glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}

void gfx_draw_tv_oes(M4 model, unsigned oesTex, float crtScan, float timeSec, float videoAspect, float screenAspect) {
	if (!oesProg) {
		GLuint v = compile(GL_VERTEX_SHADER, OES_VS);
		GLuint f = compile(GL_FRAGMENT_SHADER, OES_FS);
		oesProg = glCreateProgram();
		glAttachShader(oesProg, v); glAttachShader(oesProg, f);
		glLinkProgram(oesProg);
		glDeleteShader(v); glDeleteShader(f);
		oMvp = glGetUniformLocation(oesProg, "uMvp");
		oTex = glGetUniformLocation(oesProg, "uTex");
		oCrt = glGetUniformLocation(oesProg, "uCrt");
		oTime = glGetUniformLocation(oesProg, "uTime");
		oFit = glGetUniformLocation(oesProg, "uFit");
	}
	float sx = 1.0f, sy = 1.0f, ox = 0.0f, oy = 0.0f;
	if (videoAspect > 0.1f && screenAspect > 0.1f) {
		if (videoAspect > screenAspect) {
			sy = videoAspect / screenAspect;
			oy = 0.5f * (1.0f - sy);
		} else {
			sx = screenAspect / videoAspect;
			ox = 0.5f * (1.0f - sx);
		}
	}
	glUseProgram(oesProg);
	M4 mvp = mmul(PV, model);
	glUniformMatrix4fv(oMvp, 1, GL_FALSE, mvp.m);
	glUniform1f(oCrt, crtScan);
	glUniform1f(oTime, timeSec);
	glUniform4f(oFit, sx, sy, ox, oy);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_EXTERNAL_OES, oesTex);
	glUniform1i(oTex, 0);
	glDisable(GL_CULL_FACE);
	glBindVertexArray(meshes[MESH_QUAD].vao);
	glDrawElements(GL_TRIANGLES, meshes[MESH_QUAD].count, meshes[MESH_QUAD].itype, 0);
	glBindVertexArray(0);
	if (cullOn) glEnable(GL_CULL_FACE);
	glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
	glUseProgram(prog);
}

void gfx_mesh_sub(int mesh, int first, const GfxVtx *v, int n) {
	glBindBuffer(GL_ARRAY_BUFFER, meshes[mesh].vbo);
	glBufferSubData(GL_ARRAY_BUFFER, first * (GLsizeiptr)sizeof(GfxVtx), n * (GLsizeiptr)sizeof(GfxVtx), v);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
}
