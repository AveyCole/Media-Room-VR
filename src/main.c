// Media Room VR: OpenXR + GLES3 + AAudio NativeActivity entry point.
#include <android_native_app_glue.h>
#include <android/log.h>
#include <aaudio/AAudio.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <jni.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "gfx.h"
#include "world.h"
#include "bridge.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "MediaRoom", __VA_ARGS__)
#define CHK(x) do { XrResult r_ = (x); if (XR_FAILED(r_)) { LOG("%s failed: %d (line %d)", #x, r_, __LINE__); return false; } } while (0)

// ---------------------------------------------------------------- EGL
static EGLDisplay eglDpy; static EGLConfig eglCfg; static EGLContext eglCtx; static EGLSurface eglSurf;
static bool egl_init(void) {
	eglDpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	eglInitialize(eglDpy, NULL, NULL);
	const EGLint attr[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0,
	                        EGL_STENCIL_SIZE, 0, EGL_SAMPLES, 0, EGL_RENDERABLE_TYPE, 0x40,
	                        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
	EGLint n = 0;
	if (!eglChooseConfig(eglDpy, attr, &eglCfg, 1, &n) || n < 1) return false;
	const EGLint ctxAttr[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
	eglCtx = eglCreateContext(eglDpy, eglCfg, EGL_NO_CONTEXT, ctxAttr);
	if (eglCtx == EGL_NO_CONTEXT) return false;
	const EGLint pb[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
	eglSurf = eglCreatePbufferSurface(eglDpy, eglCfg, pb);
	return eglMakeCurrent(eglDpy, eglSurf, eglSurf, eglCtx) == EGL_TRUE;
}

// ---------------------------------------------------------------- AAudio (VCR SFX)
static AAudioStream *stream;
static aaudio_data_callback_result_t on_audio(AAudioStream *s, void *ud, void *data, int32_t frames) {
	(void)s; (void)ud;
	world_audio((int16_t *)data, frames);
	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void audio_open(void);
static void *audio_restart(void *a) { (void)a; if (stream) { AAudioStream_close(stream); stream = NULL; } audio_open(); return NULL; }
static void on_audio_error(AAudioStream *s, void *ud, aaudio_result_t err) {
	(void)s; (void)ud;
	if (err == AAUDIO_ERROR_DISCONNECTED) { pthread_t t; pthread_create(&t, NULL, audio_restart, NULL); pthread_detach(t); }
}
static void audio_open(void) {
	AAudioStreamBuilder *b;
	if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
	AAudioStreamBuilder_setSampleRate(b, 32000);
	AAudioStreamBuilder_setChannelCount(b, 2);
	AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
	AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
	AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
	AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
	AAudioStreamBuilder_setDataCallback(b, on_audio, NULL);
	AAudioStreamBuilder_setErrorCallback(b, on_audio_error, NULL);
	AAudioStream *s = NULL;
	aaudio_result_t r = AAudioStreamBuilder_openStream(b, &s);
	AAudioStreamBuilder_delete(b);
	if (r != AAUDIO_OK) return;
	AAudioStream_setBufferSizeInFrames(s, AAudioStream_getFramesPerBurst(s) * 2);
	if (AAudioStream_requestStart(s) != AAUDIO_OK) { AAudioStream_close(s); return; }
	stream = s;
}

// ---------------------------------------------------------------- OpenXR
static XrInstance inst; static XrSystemId sys; static XrSession sess;
static XrSpace stage, headSpace;
static XrSessionState state = XR_SESSION_STATE_UNKNOWN;
static bool running, focused, quit;
typedef struct {
	XrSwapchain sc; int w, h; uint32_t n;
	XrSwapchainImageOpenGLESKHR img[8];
	GLuint fbo[8], depth;
} Eye;
static Eye eyes[2];
static XrViewConfigurationView vcv[2];
static XrActionSet aset;
static XrAction aGrip, aAim, aTrig, aSqueeze, aStick, aLower, aUpper, aHeight, aHaptic;
static XrPath hand[2];
static XrSpace gripSpace[2], aimSpace[2];

static XrPath path(const char *s) { XrPath p = XR_NULL_PATH; xrStringToPath(inst, s, &p); return p; }
static bool make_action(XrAction *a, XrActionType t, const char *name, const char *loc) {
	XrActionCreateInfo ci = { XR_TYPE_ACTION_CREATE_INFO };
	ci.actionType = t; strcpy(ci.actionName, name); strcpy(ci.localizedActionName, loc);
	ci.countSubactionPaths = 2; ci.subactionPaths = hand;
	CHK(xrCreateAction(aset, &ci, a));
	return true;
}
static bool input_init(void) {
	XrActionSetCreateInfo asi = { XR_TYPE_ACTION_SET_CREATE_INFO };
	strcpy(asi.actionSetName, "play"); strcpy(asi.localizedActionSetName, "Play");
	CHK(xrCreateActionSet(inst, &asi, &aset));
	hand[0] = path("/user/hand/left"); hand[1] = path("/user/hand/right");
	if (!make_action(&aGrip, XR_ACTION_TYPE_POSE_INPUT, "grip", "Grip") ||
	    !make_action(&aAim, XR_ACTION_TYPE_POSE_INPUT, "aim", "Aim") ||
	    !make_action(&aTrig, XR_ACTION_TYPE_FLOAT_INPUT, "trigger", "Trigger") ||
	    !make_action(&aSqueeze, XR_ACTION_TYPE_FLOAT_INPUT, "squeeze", "Squeeze") ||
	    !make_action(&aStick, XR_ACTION_TYPE_VECTOR2F_INPUT, "stick", "Thumbstick") ||
	    !make_action(&aLower, XR_ACTION_TYPE_BOOLEAN_INPUT, "lower", "A or X") ||
	    !make_action(&aHeight, XR_ACTION_TYPE_BOOLEAN_INPUT, "height", "Toggle standing height") ||
        !make_action(&aUpper, XR_ACTION_TYPE_BOOLEAN_INPUT, "upper", "B or Y") ||
	    !make_action(&aHaptic, XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "Haptic")) return false;
	XrActionSuggestedBinding b[] = {
		{ aGrip, path("/user/hand/left/input/grip/pose") }, { aGrip, path("/user/hand/right/input/grip/pose") },
		{ aAim, path("/user/hand/left/input/aim/pose") }, { aAim, path("/user/hand/right/input/aim/pose") },
		{ aTrig, path("/user/hand/left/input/trigger/value") }, { aTrig, path("/user/hand/right/input/trigger/value") },
		{ aSqueeze, path("/user/hand/left/input/squeeze/value") }, { aSqueeze, path("/user/hand/right/input/squeeze/value") },
		{ aStick, path("/user/hand/left/input/thumbstick") }, { aStick, path("/user/hand/right/input/thumbstick") },
		{ aLower, path("/user/hand/left/input/x/click") }, { aLower, path("/user/hand/right/input/a/click") },
		{ aHeight, path("/user/hand/left/input/thumbstick/click") },
        { aUpper, path("/user/hand/left/input/y/click") }, { aUpper, path("/user/hand/right/input/b/click") },
		{ aHaptic, path("/user/hand/left/output/haptic") }, { aHaptic, path("/user/hand/right/output/haptic") },
	};
	XrInteractionProfileSuggestedBinding sb = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
	sb.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
	sb.suggestedBindings = b; sb.countSuggestedBindings = sizeof b / sizeof b[0];
	CHK(xrSuggestInteractionProfileBindings(inst, &sb));
	for (int h = 0; h < 2; h++) {
		XrActionSpaceCreateInfo si = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
		si.poseInActionSpace.orientation.w = 1; si.subactionPath = hand[h];
		si.action = aGrip; CHK(xrCreateActionSpace(sess, &si, &gripSpace[h]));
		si.action = aAim; CHK(xrCreateActionSpace(sess, &si, &aimSpace[h]));
	}
	XrSessionActionSetsAttachInfo at = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
	at.countActionSets = 1; at.actionSets = &aset;
	CHK(xrAttachSessionActionSets(sess, &at));
	return true;
}

static bool xr_init(struct android_app *app) {
	PFN_xrInitializeLoaderKHR initLoader = NULL;
	xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction *)&initLoader);
	if (initLoader) {
		XrLoaderInitInfoAndroidKHR li = { XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR };
		li.applicationVM = app->activity->vm; li.applicationContext = app->activity->clazz;
		initLoader((const XrLoaderInitInfoBaseHeaderKHR *)&li);
	}
	const char *ext[] = { XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME, XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME };
	XrInstanceCreateInfoAndroidKHR ai = { XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR };
	ai.applicationVM = app->activity->vm; ai.applicationActivity = app->activity->clazz;
	XrInstanceCreateInfo ci = { XR_TYPE_INSTANCE_CREATE_INFO };
	ci.next = &ai;
	strcpy(ci.applicationInfo.applicationName, "Media Room");
	ci.applicationInfo.applicationVersion = 1;
	strcpy(ci.applicationInfo.engineName, "none");
	ci.applicationInfo.apiVersion = XR_API_VERSION_1_0;
	ci.enabledExtensionCount = 2; ci.enabledExtensionNames = ext;
	CHK(xrCreateInstance(&ci, &inst));
	XrSystemGetInfo sg = { XR_TYPE_SYSTEM_GET_INFO };
	sg.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
	CHK(xrGetSystem(inst, &sg, &sys));

	PFN_xrGetOpenGLESGraphicsRequirementsKHR req = NULL;
	CHK(xrGetInstanceProcAddr(inst, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&req));
	XrGraphicsRequirementsOpenGLESKHR gr = { XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR };
	CHK(req(inst, sys, &gr));
	if (!egl_init()) return false;

	XrGraphicsBindingOpenGLESAndroidKHR gb = { XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR };
	gb.display = eglDpy; gb.config = eglCfg; gb.context = eglCtx;
	XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO };
	sci.next = &gb; sci.systemId = sys;
	CHK(xrCreateSession(inst, &sci, &sess));

	XrReferenceSpaceCreateInfo rs = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
	rs.poseInReferenceSpace.orientation.w = 1;
	rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
	if (XR_FAILED(xrCreateReferenceSpace(sess, &rs, &stage))) {
		rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
		rs.poseInReferenceSpace.position.y = -1.6f;
		CHK(xrCreateReferenceSpace(sess, &rs, &stage));
		rs.poseInReferenceSpace.position.y = 0;
	}
	rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
	CHK(xrCreateReferenceSpace(sess, &rs, &headSpace));

	uint32_t nv = 0;
	vcv[0].type = vcv[1].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
	CHK(xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nv, vcv));
	static int64_t fmts[256]; uint32_t nf = 0;
	CHK(xrEnumerateSwapchainFormats(sess, 0, &nf, NULL));
	if (nf > 256) nf = 256;
	CHK(xrEnumerateSwapchainFormats(sess, nf, &nf, fmts));
	int64_t fmt = fmts[0];
	for (uint32_t i = 0; i < nf; i++) if (fmts[i] == GL_SRGB8_ALPHA8) fmt = GL_SRGB8_ALPHA8;
	for (int e = 0; e < 2; e++) {
		Eye *E = &eyes[e];
		E->w = (int)vcv[e].recommendedImageRectWidth;
		E->h = (int)vcv[e].recommendedImageRectHeight;
		XrSwapchainCreateInfo si = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
		si.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
		si.format = fmt; si.sampleCount = 1; si.width = (uint32_t)E->w; si.height = (uint32_t)E->h;
		si.faceCount = 1; si.arraySize = 1; si.mipCount = 1;
		CHK(xrCreateSwapchain(sess, &si, &E->sc));
		CHK(xrEnumerateSwapchainImages(E->sc, 0, &E->n, NULL));
		if (E->n > 8) E->n = 8;
		for (uint32_t i = 0; i < E->n; i++) E->img[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
		CHK(xrEnumerateSwapchainImages(E->sc, E->n, &E->n, (XrSwapchainImageBaseHeader *)E->img));
		glGenRenderbuffers(1, &E->depth);
		glBindRenderbuffer(GL_RENDERBUFFER, E->depth);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, E->w, E->h);
		glGenFramebuffers((GLsizei)E->n, E->fbo);
		for (uint32_t i = 0; i < E->n; i++) {
			glBindFramebuffer(GL_FRAMEBUFFER, E->fbo[i]);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, E->img[i].image, 0);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, E->depth);
		}
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	gfx_set_encode(fmt != GL_SRGB8_ALPHA8);
	return input_init();
}

static void poll_xr_events(void) {
	XrEventDataBuffer ev;
	for (;;) {
		ev.type = XR_TYPE_EVENT_DATA_BUFFER; ev.next = NULL;
		if (xrPollEvent(inst, &ev) != XR_SUCCESS) break;
		if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
			XrEventDataSessionStateChanged *sc = (XrEventDataSessionStateChanged *)&ev;
			state = sc->state;
			if (state == XR_SESSION_STATE_READY) {
				XrSessionBeginInfo bi = { XR_TYPE_SESSION_BEGIN_INFO };
				bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
				if (XR_SUCCEEDED(xrBeginSession(sess, &bi))) running = true;
			} else if (state == XR_SESSION_STATE_STOPPING) {
				world_pause();
				xrEndSession(sess); running = false;
			} else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
				quit = true;
			}
			focused = (state == XR_SESSION_STATE_FOCUSED);
		}
	}
}

static V3 xrv(XrVector3f p) { return v3(p.x, p.y, p.z); }
static Q4 xrq(XrQuaternionf q) { return q4(q.x, q.y, q.z, q.w); }

static void frame(void) {
	static XrTime prevTime = 0;
	XrFrameWaitInfo wi = { XR_TYPE_FRAME_WAIT_INFO };
	XrFrameState fs = { XR_TYPE_FRAME_STATE };
	if (XR_FAILED(xrWaitFrame(sess, &wi, &fs))) return;
	XrFrameBeginInfo bi = { XR_TYPE_FRAME_BEGIN_INFO };
	if (XR_FAILED(xrBeginFrame(sess, &bi))) return;

	float dt = prevTime ? (float)((fs.predictedDisplayTime - prevTime) * 1e-9) : 1.0f / 72.0f;
	prevTime = fs.predictedDisplayTime;

	HandIn hands[2] = { 0 };
	Haptic hap[2] = { 0 };
	if (focused) {
		XrActiveActionSet aas = { aset, XR_NULL_PATH };
		XrActionsSyncInfo si = { XR_TYPE_ACTIONS_SYNC_INFO, NULL, 1, &aas };
		xrSyncActions(sess, &si);
	}

	V3 rigP; Q4 rigR;
	XrSpaceLocation hl = { XR_TYPE_SPACE_LOCATION };
	xrLocateSpace(headSpace, stage, fs.predictedDisplayTime, &hl);
	V3 headS = xrv(hl.pose.position); Q4 headR = xrq(hl.pose.orientation);
    XrActionStateGetInfo heightInfo = { XR_TYPE_ACTION_STATE_GET_INFO, NULL, aHeight, hand[0] };
    XrActionStateBoolean heightClick = { XR_TYPE_ACTION_STATE_BOOLEAN };
    bool pressed = focused && XR_SUCCEEDED(xrGetActionStateBoolean(sess,&heightInfo,&heightClick))
        && heightClick.isActive && heightClick.currentState;
    world_height(dt,headS.y,pressed);
    world_rig(&rigP, &rigR);

	for (int h = 0; h < 2; h++) {
		XrSpaceLocation gl = { XR_TYPE_SPACE_LOCATION }, al = { XR_TYPE_SPACE_LOCATION };
		xrLocateSpace(gripSpace[h], stage, fs.predictedDisplayTime, &gl);
		xrLocateSpace(aimSpace[h], stage, fs.predictedDisplayTime, &al);
		if ((gl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
		    (al.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
			hands[h].valid = true;
			hands[h].gripPos = vadd(rigP, qrot(rigR, xrv(gl.pose.position)));
			hands[h].gripRot = qmul(rigR, xrq(gl.pose.orientation));
			hands[h].aimPos  = vadd(rigP, qrot(rigR, xrv(al.pose.position)));
			hands[h].aimRot  = qmul(rigR, xrq(al.pose.orientation));
		}
		XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO, NULL, 0, hand[h] };
		XrActionStateFloat fl = { XR_TYPE_ACTION_STATE_FLOAT };
		XrActionStateBoolean bl = { XR_TYPE_ACTION_STATE_BOOLEAN };
		XrActionStateVector2f v2 = { XR_TYPE_ACTION_STATE_VECTOR2F };
		gi.action = aTrig;    xrGetActionStateFloat(sess, &gi, &fl);    hands[h].trigger = fl.currentState;
		gi.action = aSqueeze; xrGetActionStateFloat(sess, &gi, &fl);    hands[h].squeeze = fl.currentState;
		gi.action = aStick;   xrGetActionStateVector2f(sess, &gi, &v2); hands[h].stickX = v2.currentState.x; hands[h].stickY = v2.currentState.y;
		gi.action = aLower;   xrGetActionStateBoolean(sess, &gi, &bl);  hands[h].lower = bl.currentState != 0;
		gi.action = aUpper;   xrGetActionStateBoolean(sess, &gi, &bl);  hands[h].upper = bl.currentState != 0;
	}

	world_update(dt, headS, headR, hands, hap);

	for (int h = 0; h < 2; h++) {
		if (hap[h].amp > 0.01f && focused) {
			XrHapticVibration vib = { XR_TYPE_HAPTIC_VIBRATION };
			vib.amplitude = hap[h].amp;
			vib.duration = (XrDuration)(hap[h].sec * 1e9f);
			vib.frequency = XR_FREQUENCY_UNSPECIFIED;
			XrHapticActionInfo hi = { XR_TYPE_HAPTIC_ACTION_INFO, NULL, aHaptic, hand[h] };
			xrApplyHapticFeedback(sess, &hi, (const XrHapticBaseHeader *)&vib);
		}
	}

	XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
	XrCompositionLayerProjectionView views[2] = { { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW }, { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW } };
	const XrCompositionLayerBaseHeader *layers[1] = { (const XrCompositionLayerBaseHeader *)&layer };
	uint32_t layerCount = 0;

	if (fs.shouldRender) {
		world_rig(&rigP, &rigR);
		XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO, NULL, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, fs.predictedDisplayTime, stage };
		XrViewState vs = { XR_TYPE_VIEW_STATE };
		XrView v[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
		uint32_t nv = 0;
		if (XR_SUCCEEDED(xrLocateViews(sess, &li, &vs, 2, &nv, v)) && nv == 2) {
			for (int e = 0; e < 2; e++) {
				Eye *E = &eyes[e];
				uint32_t idx = 0;
				XrSwapchainImageAcquireInfo ai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
				xrAcquireSwapchainImage(E->sc, &ai, &idx);
				XrSwapchainImageWaitInfo wti = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, NULL, XR_INFINITE_DURATION };
				xrWaitSwapchainImage(E->sc, &wti);

				glBindFramebuffer(GL_FRAMEBUFFER, E->fbo[idx]);
				glViewport(0, 0, E->w, E->h);
				glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

				V3 ep = vadd(rigP, qrot(rigR, xrv(v[e].pose.position)));
				Q4 eq = qmul(rigR, xrq(v[e].pose.orientation));
				M4 proj = mfrustum(v[e].fov.angleLeft, v[e].fov.angleRight, v[e].fov.angleDown, v[e].fov.angleUp, 0.05f, 40.0f);
				M4 view = mview(ep, eq);
				gfx_begin_eye(proj, view, ep);
				world_render();

				glBindFramebuffer(GL_FRAMEBUFFER, 0);
				XrSwapchainImageReleaseInfo ri = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
				xrReleaseSwapchainImage(E->sc, &ri);

				views[e].pose = v[e].pose;
				views[e].fov = v[e].fov;
				views[e].subImage.swapchain = E->sc;
				views[e].subImage.imageRect.extent.width = E->w;
				views[e].subImage.imageRect.extent.height = E->h;
			}
			layer.space = stage;
			layer.viewCount = 2;
			layer.views = views;
			layerCount = 1;
		}
	}

	XrFrameEndInfo ei = { XR_TYPE_FRAME_END_INFO };
	ei.displayTime = fs.predictedDisplayTime;
	ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
	ei.layerCount = layerCount;
	ei.layers = layers;
	xrEndFrame(sess, &ei);
}

static void on_cmd(struct android_app *app, int32_t cmd) {
	(void)app;
	switch (cmd) {
	case APP_CMD_PAUSE: world_pause(); break;
	case APP_CMD_DESTROY: quit = true; break;
	}
}

void android_main(struct android_app *app) {
	app->onAppCmd = on_cmd;
	JNIEnv *env = NULL;
	(*app->activity->vm)->AttachCurrentThread(app->activity->vm, &env, NULL);
	bridge_init(app->activity->vm, app->activity->clazz);
	if (!xr_init(app)) {
		LOG("OpenXR didn't start");
		ANativeActivity_finish(app->activity);
	} else {
		if (!gfx_init()) LOG("gfx_init failed");
		world_init();
		audio_open();
	}

	while (!app->destroyRequested) {
		int ev; struct android_poll_source *src;
		int timeout = (running || !inst) ? 0 : 100;
		while (ALooper_pollOnce(timeout, NULL, &ev, (void **)&src) >= 0) {
			if (src) src->process(app, src);
			if (app->destroyRequested) break;
			timeout = 0;
		}
		if (app->destroyRequested || !inst) continue;
		poll_xr_events();
		if (quit) { ANativeActivity_finish(app->activity); quit = false; }
		if (running) frame();
	}
	world_pause();
	if (stream) { AAudioStream_requestStop(stream); AAudioStream_close(stream); stream = NULL; }
	if (sess) { xrDestroySession(sess); sess = XR_NULL_HANDLE; }
	if (inst) { xrDestroyInstance(inst); inst = XR_NULL_HANDLE; }
	(*app->activity->vm)->DetachCurrentThread(app->activity->vm);
}
