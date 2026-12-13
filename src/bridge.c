#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <android/log.h>
#include "bridge.h"
#include "gfx.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "MediaRoom", __VA_ARGS__)

static JavaVM *g_vm = NULL;
static jobject g_act = NULL;
static jmethodID mGuide, mStartPlex, mInitVideo, mUpdateTex, mPlayItem, mStop, mTogglePause, mSeekRel, mNextEp, mPrevEp, mRelink, mPoll;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static BridgeState g_st = { .videoAspect = 16.0f / 9.0f };
static MediaItem g_items[MAX_MEDIA_ITEMS];
static int g_itemCount = 0;

// Pending thumbnail upload queue (filled by Java threads, drained on GL thread)
#define MAX_PENDING_THUMBS 64
typedef struct {
	int index, w, h;
	uint32_t *rgba;
} PendingThumb;
static PendingThumb g_thumbQ[MAX_PENDING_THUMBS];
static int g_thumbQHead = 0, g_thumbQTail = 0;

static JNIEnv *get_env(bool *detach) {
	*detach = false;
	if (!g_vm) return NULL;
	JNIEnv *env = NULL;
	if ((*g_vm)->GetEnv(g_vm, (void **)&env, JNI_VERSION_1_6) == JNI_EDETACHED) {
		if ((*g_vm)->AttachCurrentThread(g_vm, &env, NULL) == 0) *detach = true;
		else return NULL;
	}
	return env;
}
static void rel_env(bool detach) { if (detach && g_vm) (*g_vm)->DetachCurrentThread(g_vm); }

void bridge_init(JavaVM *vm, jobject activity) {
	g_vm = vm;
	bool det = false;
	JNIEnv *env = get_env(&det);
	if (!env) return;
	g_act = (*env)->NewGlobalRef(env, activity);
	jclass cls = (*env)->GetObjectClass(env, g_act);
	mGuide = (*env)->GetMethodID(env, cls, "guide", "(I)Ljava/lang/String;");
	mStartPlex   = (*env)->GetMethodID(env, cls, "startPlex", "()V");
	mInitVideo   = (*env)->GetMethodID(env, cls, "initVideoSurface", "(I)V");
	mUpdateTex   = (*env)->GetMethodID(env, cls, "updateVideoTexture", "()Z");
	mPlayItem    = (*env)->GetMethodID(env, cls, "playMediaItem", "(I)V");
	mStop        = (*env)->GetMethodID(env, cls, "stopPlayback", "()V");
	mTogglePause = (*env)->GetMethodID(env, cls, "togglePlayPause", "()V");
	mSeekRel     = (*env)->GetMethodID(env, cls, "seekRelative", "(I)V");
	mNextEp      = (*env)->GetMethodID(env, cls, "nextEpisode", "()V");
	mPrevEp      = (*env)->GetMethodID(env, cls, "prevEpisode", "()V");
	mRelink      = (*env)->GetMethodID(env, cls, "relinkPlex", "()V");
	mPoll        = (*env)->GetMethodID(env, cls, "pollPlaybackState", "()V");
	(*env)->DeleteLocalRef(env, cls);
	rel_env(det);
}

#define CALL_VOID(m) do { bool d_; JNIEnv *e_ = get_env(&d_); if (e_ && g_act && (m)) (*e_)->CallVoidMethod(e_, g_act, (m)); rel_env(d_); } while (0)
#define CALL_INT(m, v) do { bool d_; JNIEnv *e_ = get_env(&d_); if (e_ && g_act && (m)) (*e_)->CallVoidMethod(e_, g_act, (m), (jint)(v)); rel_env(d_); } while (0)

void bridge_start_plex(void)                 { CALL_VOID(mStartPlex); }
void bridge_init_video_surface(unsigned tex) { CALL_INT(mInitVideo, tex); }
void bridge_play_item(int index)             { CALL_INT(mPlayItem, index); }
void bridge_stop(void)                       { CALL_VOID(mStop); }
void bridge_toggle_pause(void)               { CALL_VOID(mTogglePause); }
void bridge_seek_rel(int deltaMs)            { CALL_INT(mSeekRel, deltaMs); }
void bridge_next_ep(void)                    { CALL_VOID(mNextEp); }
void bridge_prev_ep(void)                    { CALL_VOID(mPrevEp); }
void bridge_relink_plex(void)                { CALL_VOID(mRelink); }
void bridge_poll(void)                       { CALL_VOID(mPoll); }

bool bridge_update_video_texture(void) {
	bool d = false;
	JNIEnv *e = get_env(&d);
	bool r = false;
	if (e && g_act && mUpdateTex) r = (*e)->CallBooleanMethod(e, g_act, mUpdateTex) != 0;
	rel_env(d);
	return r;
}

void bridge_upload_thumbs(int maxPerFrame) {
	int done = 0;
	while (done < maxPerFrame) {
		PendingThumb pt = { 0 };
		pthread_mutex_lock(&g_lock);
		if (g_thumbQHead != g_thumbQTail) {
			pt = g_thumbQ[g_thumbQHead];
			g_thumbQHead = (g_thumbQHead + 1) % MAX_PENDING_THUMBS;
		}
		pthread_mutex_unlock(&g_lock);
		if (!pt.rgba) break;
		if (pt.index >= 0 && pt.index < MAX_MEDIA_ITEMS) {
			unsigned tex = gfx_tex_create(pt.w, pt.h, pt.rgba, false);
			pthread_mutex_lock(&g_lock);
			if (g_items[pt.index].thumbTex) gfx_tex_destroy(g_items[pt.index].thumbTex);
			g_items[pt.index].thumbTex = tex;
			g_items[pt.index].hasThumb = true;
			pthread_mutex_unlock(&g_lock);
		}
		free(pt.rgba);
		done++;
	}
}

void bridge_get_state(BridgeState *out) {
	pthread_mutex_lock(&g_lock);
	*out = g_st;
	g_st.libraryDirty = false;
	pthread_mutex_unlock(&g_lock);
}

int bridge_get_count(void) {
	pthread_mutex_lock(&g_lock);
	int n = g_itemCount;
	pthread_mutex_unlock(&g_lock);
	return n;
}

bool bridge_get_item(int index, MediaItem *out) {
	pthread_mutex_lock(&g_lock);
	bool ok = index >= 0 && index < g_itemCount;
	if (ok) *out = g_items[index];
	pthread_mutex_unlock(&g_lock);
	return ok;
}

unsigned bridge_get_thumb_tex(int index) {
	pthread_mutex_lock(&g_lock);
	unsigned t = (index >= 0 && index < g_itemCount) ? g_items[index].thumbTex : 0;
	pthread_mutex_unlock(&g_lock);
	return t;
}

// ---------------------------------------------------------------- JNI callbacks from MediaRoomActivity.java
static void copy_jstr(JNIEnv *env, jstring s, char *dst, size_t cap) {
	if (!s) { dst[0] = 0; return; }
	const char *u = (*env)->GetStringUTFChars(env, s, NULL);
	if (u) {
		strncpy(dst, u, cap - 1);
		dst[cap - 1] = 0;
		(*env)->ReleaseStringUTFChars(env, s, u);
	}
}

JNIEXPORT void JNICALL Java_com_mediaroom_vr_MediaRoomActivity_nativeOnAuthStatus(
		JNIEnv *env, jclass cls, jint state, jstring code, jstring msg) {
	(void)cls;
	pthread_mutex_lock(&g_lock);
	g_st.authState = state;
	copy_jstr(env, code, g_st.pinCode, sizeof g_st.pinCode);
	copy_jstr(env, msg, g_st.statusMsg, sizeof g_st.statusMsg);
	pthread_mutex_unlock(&g_lock);
	LOG("Auth state=%d",state);
}

JNIEXPORT void JNICALL Java_com_mediaroom_vr_MediaRoomActivity_nativeOnLibraryReset(JNIEnv *env, jclass cls) {
	(void)env; (void)cls;
	pthread_mutex_lock(&g_lock);
	g_itemCount = 0;
	g_st.movieCount = 0;
	g_st.seasonCount = 0;
	g_st.totalCount = 0;
	memset(g_items, 0, sizeof g_items);
	pthread_mutex_unlock(&g_lock);
}

JNIEXPORT void JNICALL Java_com_mediaroom_vr_MediaRoomActivity_nativeAddMediaItem(
		JNIEnv *env, jclass cls, jint index, jboolean isSeason, jstring title, jstring subtitle, jstring summary, jint year, jint epCount) {
	(void)cls;
	if (index < 0 || index >= MAX_MEDIA_ITEMS) return;
	pthread_mutex_lock(&g_lock);
	MediaItem *it = &g_items[index];
	memset(it, 0, sizeof *it);
	it->index = index;
	it->isSeason = isSeason != 0;
	copy_jstr(env, title, it->title, sizeof it->title);
	copy_jstr(env, subtitle, it->subtitle, sizeof it->subtitle);
	copy_jstr(env, summary, it->summary, sizeof it->summary);
	it->year = year;
	it->episodeCount = epCount;
	if (index + 1 > g_itemCount) g_itemCount = index + 1;
	pthread_mutex_unlock(&g_lock);
}

JNIEXPORT void JNICALL Java_com_mediaroom_vr_MediaRoomActivity_nativeOnLibraryReady(
		JNIEnv *env, jclass cls, jint movies, jint seasons) {
	(void)env; (void)cls;
	pthread_mutex_lock(&g_lock);
	g_st.movieCount = movies;
	g_st.seasonCount = seasons;
	g_st.totalCount = g_itemCount;
	g_st.libraryDirty = true;
	pthread_mutex_unlock(&g_lock);
	LOG("Library ready: %d movies, %d seasons", movies, seasons);
}

JNIEXPORT void JNICALL Java_com_mediaroom_vr_MediaRoomActivity_nativeOnThumbReady(
		JNIEnv *env, jclass cls, jint index, jint w, jint h, jbyteArray rgba) {
	(void)cls;
	if (index < 0 || index >= MAX_MEDIA_ITEMS || !rgba || w <= 0 || h <= 0) return;
	size_t bytes = (size_t)w * (size_t)h * 4;
	uint32_t *buf = (uint32_t *)malloc(bytes);
	if (!buf) return;
	(*env)->GetByteArrayRegion(env, rgba, 0, (jsize)bytes, (jbyte *)buf);
	pthread_mutex_lock(&g_lock);
	int next = (g_thumbQTail + 1) % MAX_PENDING_THUMBS;
	if (next != g_thumbQHead) {
		g_thumbQ[g_thumbQTail].index = index;
		g_thumbQ[g_thumbQTail].w = w;
		g_thumbQ[g_thumbQTail].h = h;
		g_thumbQ[g_thumbQTail].rgba = buf;
		g_thumbQTail = next;
	} else {
		free(buf);
	}
	pthread_mutex_unlock(&g_lock);
}

JNIEXPORT void JNICALL Java_com_mediaroom_vr_MediaRoomActivity_nativeOnPlaybackState(
		JNIEnv *env, jclass cls, jint state, jboolean isPlaying, jint posMs, jint durMs, jint epNum, jint epCount, jstring epTitle, jfloat aspect) {
	(void)cls;
	pthread_mutex_lock(&g_lock);
	g_st.playState = state;
	g_st.isPlaying = isPlaying != 0;
	g_st.posMs = posMs;
	g_st.durMs = durMs;
	g_st.epNum = epNum;
	g_st.epCount = epCount;
	copy_jstr(env, epTitle, g_st.epTitle, sizeof g_st.epTitle);
	if (aspect > 0.2f && aspect < 4.0f) g_st.videoAspect = aspect;
	pthread_mutex_unlock(&g_lock);
}

void bridge_guide(int cmd, char *out, int size) {
    bool detach=false;
    JNIEnv *e=get_env(&detach);
    strncpy(out,"Guide unavailable",size);
    if(e && g_act && mGuide) {
        jstring s=(jstring)(*e)->CallObjectMethod(e,g_act,mGuide,(jint)cmd);
        if((*e)->ExceptionCheck(e)) (*e)->ExceptionClear(e);
        else if(s) {
            const char *str=(*e)->GetStringUTFChars(e,s,NULL);
            if(str){ strncpy(out,str,size-1); out[size-1]=0; (*e)->ReleaseStringUTFChars(e,s,str); }
            (*e)->DeleteLocalRef(e,s);
        }
    }
    rel_env(detach);
}
