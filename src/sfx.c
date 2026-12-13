#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include "sfx.h"

static atomic_int g_req = 0;
static int curKind = 0;
static int curPos = 0, curLen = 0;
static uint32_t rng = 0x12345678u;

static float frand(void) {
	rng = rng * 1664525u + 1013904223u;
	return ((int32_t)(rng >> 8) / 8388608.0f) - 1.0f;
}

void sfx_play(int kind) {
	atomic_store(&g_req, kind);
}

void sfx_render(int16_t *out, int frames) {
	int req = atomic_exchange(&g_req, 0);
	if (req) {
		curKind = req;
		curPos = 0;
		switch (req) {
		case SFX_SLIDE: curLen=13120;break;
        case SFX_GRAB:   curLen = 2800;  break; // ~90ms plastic clack
		case SFX_CLICK:  curLen = 1800;  break; // ~55ms VCR button click
		case SFX_INSERT: curLen = 24000; break; // ~0.75s motorized clunk + whir + lock
		case SFX_EJECT:  curLen = 19000; break; // ~0.60s whir + pop
		default:         curLen = 0;     break;
		}
	}
	if (!curKind || curPos >= curLen) {
		memset(out, 0, (size_t)frames * 4);
		curKind = 0;
		return;
	}
	for (int i = 0; i < frames; i++) {
		float s = 0.0f;
		if (curPos < curLen) {
			float t = (float)curPos / 32000.0f;
			float n = frand();
			if (curKind==SFX_SLIDE) { static float paper; if(!curPos)paper=0;paper+=.21f*(n-paper);float env=sinf(t*3.14159f/.41f);s=.15f*env*env*paper; }else if (curKind==SFX_GRAB){
				float env = expf(-t * 55.0f);
				s = (0.5f * n + 0.5f * sinf(t * 2.0f * 3.14159f * 420.0f)) * env * 0.25f;
			} else if (curKind == SFX_CLICK) {
				float env = expf(-t * 95.0f);
				s = (0.4f * n + 0.6f * sinf(t * 2.0f * 3.14159f * 950.0f)) * env * 0.28f;
			} else if (curKind == SFX_INSERT) {
				// Clunk at 0s, servo whir 0.06..0.55s, lock click at 0.60s
				float clunk = expf(-t * 40.0f) * sinf(t * 2.0f * 3.14159f * 130.0f) * 0.45f;
				float whirEnv = (t > 0.06f && t < 0.58f) ? sinf((t - 0.06f) / 0.52f * 3.14159f) : 0.0f;
				float whir = whirEnv * (0.14f * sinf(t * 2.0f * 3.14159f * (185.0f + 45.0f * t)) + 0.06f * n);
				float lockT = t - 0.60f;
				float lock = (lockT > 0.0f) ? expf(-lockT * 70.0f) * (0.4f * n + 0.6f * sinf(lockT * 2.0f * 3.14159f * 680.0f)) * 0.35f : 0.0f;
				s = clunk + whir + lock;
			} else if (curKind == SFX_EJECT) {
				// Reverse servo whir + spring pop at 0.42s
				float whirEnv = (t < 0.42f) ? sinf(t / 0.42f * 3.14159f) : 0.0f;
				float whir = whirEnv * (0.15f * sinf(t * 2.0f * 3.14159f * (230.0f - 60.0f * t)) + 0.05f * n);
				float popT = t - 0.42f;
				float pop = (popT > 0.0f) ? expf(-popT * 50.0f) * (0.35f * n + 0.65f * sinf(popT * 2.0f * 3.14159f * 260.0f)) * 0.42f : 0.0f;
				s = whir + pop;
			}
			curPos++;
		}
		int16_t v = (int16_t)(s > 0.95f ? 31000 : s < -0.95f ? -31000 : s * 32767.0f);
		out[i * 2] = v;
		out[i * 2 + 1] = v;
	}
}
