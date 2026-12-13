// Giant FM-1: small vector, quaternion and matrix helpers (column-major matrices, as GL wants them)
#pragma once
#include <math.h>

typedef struct { float x, y, z; } V3;
typedef struct { float x, y, z, w; } Q4;
typedef struct { float m[16]; } M4;

static inline V3 v3(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static inline V3 vadd(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 vsub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 vmul(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float vdot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 vcross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float vlen(V3 a) { return sqrtf(vdot(a, a)); }
static inline V3 vnorm(V3 a) { float l = vlen(a); return l > 1e-6f ? vmul(a, 1.0f / l) : v3(0, 0, 0); }
static inline V3 vlerp(V3 a, V3 b, float t) { return vadd(a, vmul(vsub(b, a), t)); }

static inline Q4 q4(float x, float y, float z, float w) { Q4 q = { x, y, z, w }; return q; }
static inline Q4 qident(void) { return q4(0, 0, 0, 1); }
static inline Q4 qmul(Q4 a, Q4 b) {
	return q4(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
	          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
	          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
	          a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}
static inline Q4 qconj(Q4 q) { return q4(-q.x, -q.y, -q.z, q.w); }
static inline Q4 qaxis(V3 axis, float ang) { V3 a = vnorm(axis); float s = sinf(ang * 0.5f); return q4(a.x * s, a.y * s, a.z * s, cosf(ang * 0.5f)); }
static inline V3 qrot(Q4 q, V3 v) {
	V3 u = v3(q.x, q.y, q.z);
	V3 t = vmul(vcross(u, v), 2.0f);
	return vadd(vadd(v, vmul(t, q.w)), vcross(u, t));
}
static inline Q4 qnorm(Q4 q) { float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); return l > 0 ? q4(q.x / l, q.y / l, q.z / l, q.w / l) : qident(); }
static inline Q4 qslerp(Q4 a, Q4 b, float t) {
	float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	if (d < 0) { b = q4(-b.x, -b.y, -b.z, -b.w); d = -d; }
	if (d > 0.9995f) return qnorm(q4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t));
	float th = acosf(d), s = sinf(th), wa = sinf((1 - t) * th) / s, wb = sinf(t * th) / s;
	return q4(a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb);
}

static inline M4 mident(void) { M4 r = { { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 } }; return r; }
static inline M4 mmul(M4 a, M4 b) {
	M4 r;
	for (int c = 0; c < 4; c++) for (int rr = 0; rr < 4; rr++) {
		float s = 0;
		for (int k = 0; k < 4; k++) s += a.m[k * 4 + rr] * b.m[c * 4 + k];
		r.m[c * 4 + rr] = s;
	}
	return r;
}
// translation * rotation * scale
static inline M4 mtrs(V3 t, Q4 q, V3 s) {
	float x = q.x, y = q.y, z = q.z, w = q.w;
	M4 r;
	r.m[0] = (1 - 2 * (y * y + z * z)) * s.x; r.m[1] = (2 * (x * y + z * w)) * s.x; r.m[2] = (2 * (x * z - y * w)) * s.x; r.m[3] = 0;
	r.m[4] = (2 * (x * y - z * w)) * s.y; r.m[5] = (1 - 2 * (x * x + z * z)) * s.y; r.m[6] = (2 * (y * z + x * w)) * s.y; r.m[7] = 0;
	r.m[8] = (2 * (x * z + y * w)) * s.z; r.m[9] = (2 * (y * z - x * w)) * s.z; r.m[10] = (1 - 2 * (x * x + y * y)) * s.z; r.m[11] = 0;
	r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z; r.m[15] = 1;
	return r;
}
// the inverse of a rigid transform (rotation + translation)
static inline M4 mview(V3 pos, Q4 q) {
	Q4 iq = qconj(q);
	V3 t = qrot(iq, vmul(pos, -1));
	return mtrs(t, iq, v3(1, 1, 1));
}
// an off-axis projection from the four half-angles OpenXR gives (GL clip space, -1..1 depth)
static inline M4 mfrustum(float l, float r, float d, float u, float n, float f) {
	float tl = tanf(l), tr = tanf(r), td = tanf(d), tu = tanf(u);
	float w = tr - tl, h = tu - td;
	M4 m = { { 0 } };
	m.m[0] = 2 / w; m.m[5] = 2 / h;
	m.m[8] = (tr + tl) / w; m.m[9] = (tu + td) / h; m.m[10] = -(f + n) / (f - n); m.m[11] = -1;
	m.m[14] = -(2 * f * n) / (f - n);
	return m;
}
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
