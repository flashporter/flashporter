/* See flash_port.h. */
#include "../common/pen.h"
#include "../common/overtarget.h"
#include "flash_port.h"
#include "../common/frame_trace.h"
#include "port_hooks.h"
#include "../../flash/stage3d.h"
#include "../../flash/media.h"
#include "../../flash/sound_backend.h"

void As3_gameTablesInit(void); /* game/gen/classes.c */

FlashKey Flash_keyMap[FLASH_MAX_KEYS] = {
	{PORT_BTN_UP, 38}, {PORT_BTN_DOWN, 40}, {PORT_BTN_LEFT, 37}, {PORT_BTN_RIGHT, 39},
	{PORT_BTN_A, 88}, {PORT_BTN_B, 67}, {PORT_BTN_X, 90}, {PORT_BTN_Y, 32},
	{PORT_BTN_L, 16}, {PORT_BTN_R, 17}, {PORT_BTN_SELECT, 27}, {PORT_BTN_START, 13},
};

int Flash_stageW, Flash_stageH;
/* FlashMediaBackend_musicEnabled / masterVolume: flash/sound_backend.c */
static Any stage;
#ifdef FLASH_AVM1_PLAYER
#include "../../as3/avm1.h" /* avm1_clips, avm1_program ...: the movie's generated data */
static Avm1 *movieVM;
static Any movieRoot;
static double movieTime;
static unsigned movieMouse;
static struct { uint32_t code, chr; bool down; } movieKeys[16]; /* the key events since the movie's last frame */
static int movieKeyCount;

Any Flash_movieRoot(void)
{
	return movieRoot;
}

static void movie_button_found(const char *path, const char *text, Number x, Number y, Number w, Number h)
{
	Number s, ox, oy;
	Flash_fitBottom(&s, &ox, &oy);
	fprintf(stderr, "button %u %s%s stage %.0f,%.0f %.0fx%.0f touch %.0f %.0f\n", (unsigned)PortHooks_frame, path, text, x, y, w, h,
		ox + (x + w / 2) * s, oy + (y + h / 2) * s);
}

/* diagnosis for writing a play: FLASH_BUTTONS=100 names every button there is, with the lower screen's point for it, each 100 frames */
static void list_movie_buttons(void)
{
	static int every = -1;
	if (every < 0) {
		const char *asked = getenv("FLASH_BUTTONS");
		every = asked != NULL ? atoi(asked) : 0;
	}
	if (every > 0 && PortHooks_frame % every == 0) {
		Avm1Movie_buttons(movieRoot, movie_button_found);
	}
}
static bool movie_key(uint32_t code);
static Any movie_picture(int id)
{
	DisplayObject *picture = SwfTimeline_create(id, NULL);
	return picture ? any_obj(picture) : ANY_UNDEF;
}

static void movie_soon(int id, bool likely)
{
	SwfTimeline_soon(id, likely, false);
}

static void movie_renew(int id)
{
	SwfTimeline_soon(id, false, true);
}

typedef struct MovieVoice {
	bool active;
	int voice;
	Number volume;
	Number pan;
} MovieVoice;
static MovieVoice movieVoices[32];

static int find_movie_voice(int voice)
{
	for (int i = 0; i < (int)(sizeof movieVoices / sizeof movieVoices[0]); i++) {
		if (movieVoices[i].active && movieVoices[i].voice == voice) {
			return i;
		}
	}
	return -1;
}

static Number clamp_range(Number v, Number lo, Number hi)
{
	if (isnan(v) || v < lo) {
		return lo;
	}
	if (v > hi) {
		return hi;
	}
	return v;
}

/* FLASH_SOUND_LOG=1: every AS2 Sound load / start / stop, on stderr (which file plays at which frame) */
static bool movie_sound_log(void)
{
	static int on = -1;
	if (on < 0) {
		on = getenv("FLASH_SOUND_LOG") != NULL;
	}
	return on;
}

/* a sound file by path: SoundBackend_load when it is in the assets; -1 when it is not */
static int movie_sound_file(const char *path, const char *who)
{
	int got = SoundBackend_exists(path) ? SoundBackend_load(path) : -1;
	if (movie_sound_log()) {
		fprintf(stderr, "SNDLOAD frame %u %s -> %s (%d)\n", (unsigned)PortHooks_frame, who != NULL ? who : "?", path, got);
	}
	return got;
}

static int movie_sound_load(const char *name)
{
	if (name == NULL || !name[0]) {
		return -1;
	}
	int symId = -1;
	for (int i = 0; i < avm1_symbolCount; i++) {
		if (avm1_symbols[i].name != NULL && strcmp(avm1_symbols[i].name, name) == 0) {
			symId = avm1_symbols[i].id;
			break;
		}
	}
	char path[160];
	if (strncmp(name, "_swf/", 5) == 0) { /* a sound of a loaded SWF, in its own folder (avm1_load.inc sound_of) */
		static const char *const ENDS[] = {"mp3", "wav"};
		for (int i = 0; i < 2; i++) {
			snprintf(path, sizeof path, "%s.%s", name, ENDS[i]);
			if (SoundBackend_exists(path)) {
				return movie_sound_file(path, name);
			}
		}
		return -1;
	}
	if (symId >= 0) {
		snprintf(path, sizeof path, "_swf/sound%d.mp3", symId);
		if (SoundBackend_exists(path)) {
			return movie_sound_file(path, name);
		}
		snprintf(path, sizeof path, "_swf/sound%d.wav", symId);
		if (SoundBackend_exists(path)) {
			return movie_sound_file(path, name);
		}
	}
	/* the movie timeline's own sound events (avm1.c StartSound / SoundStreamBlock): "sound<id>" and
	   "stream_<timeline id>" are named after the files tools/port.py made in _swf (sound<id>.mp3 and
	   soundstream_<id>.mp3), not exported symbol names */
	if (strncmp(name, "stream_", 7) == 0) {
		snprintf(path, sizeof path, "_swf/sound%s.mp3", name);
		if (SoundBackend_exists(path)) {
			return movie_sound_file(path, name);
		}
		snprintf(path, sizeof path, "_swf/sound%s.wav", name);
		if (SoundBackend_exists(path)) {
			return movie_sound_file(path, name);
		}
	} else if (strncmp(name, "sound", 5) == 0) {
		snprintf(path, sizeof path, "_swf/%s.mp3", name);
		if (SoundBackend_exists(path)) {
			return movie_sound_file(path, name);
		}
		snprintf(path, sizeof path, "_swf/%s.wav", name);
		if (SoundBackend_exists(path)) {
			return movie_sound_file(path, name);
		}
	}
	if (SoundBackend_exists(name)) {
		return movie_sound_file(name, name);
	}
	if (movie_sound_log()) {
		fprintf(stderr, "SNDLOAD frame %u %s -> missing\n", (unsigned)PortHooks_frame, name);
	}
	return -1;
}

static int movie_sound_play(int sound, Number startMs, int loops, Number volume, Number pan)
{
	Number vol01 = clamp_range(volume, 0, 100) / 100.0;
	Number pan11 = clamp_range(pan, -100, 100) / 100.0;
	int backendLoops = loops > 1 ? loops - 1 : 0;
	int v = SoundBackend_play(sound, startMs, backendLoops, vol01, pan11);
	if (movie_sound_log()) {
		fprintf(stderr, "SNDPLAY frame %u sound %d start %.0f loops %d vol %.2f -> voice %d\n", (unsigned)PortHooks_frame, sound,
			(double)startMs, loops, (double)vol01, v);
	}
	if (v >= 0) {
		int idx = find_movie_voice(v);
		if (idx < 0) {
			for (int i = 0; i < (int)(sizeof movieVoices / sizeof movieVoices[0]); i++) {
				if (!movieVoices[i].active) {
					idx = i;
					break;
				}
			}
		}
		if (idx >= 0) {
			movieVoices[idx].active = true;
			movieVoices[idx].voice = v;
			movieVoices[idx].volume = vol01;
			movieVoices[idx].pan = pan11;
		}
	}
	return v;
}

static void movie_sound_stop(int voice)
{
	if (voice == AVM1_ALL_VOICES) {
		for (int i = 0; i < (int)(sizeof movieVoices / sizeof movieVoices[0]); i++) {
			if (movieVoices[i].active) {
				movie_sound_stop(movieVoices[i].voice);
			}
		}
		return;
	}
	if (movie_sound_log()) {
		fprintf(stderr, "SNDSTOP frame %u voice %d\n", (unsigned)PortHooks_frame, voice);
	}
	SoundBackend_stop(voice);
	int idx = find_movie_voice(voice);
	if (idx >= 0) {
		movieVoices[idx].active = false;
	}
}

static void movie_sound_setVolume(int voice, Number volume)
{
	Number vol01 = clamp_range(volume, 0, 100) / 100.0;
	int idx = find_movie_voice(voice);
	Number pan11 = 0;
	if (idx >= 0) {
		movieVoices[idx].volume = vol01;
		pan11 = movieVoices[idx].pan;
	}
	SoundBackend_setTransform(voice, vol01, pan11);
}

static void movie_sound_setPan(int voice, Number pan)
{
	Number pan11 = clamp_range(pan, -100, 100) / 100.0;
	int idx = find_movie_voice(voice);
	Number vol01 = 1;
	if (idx >= 0) {
		movieVoices[idx].pan = pan11;
		vol01 = movieVoices[idx].volume;
	}
	SoundBackend_setTransform(voice, vol01, pan11);
}

static bool movie_sound_finished(int voice)
{
	return SoundBackend_finished(voice);
}

static Number movie_sound_position(int voice)
{
	return SoundBackend_position(voice);
}

static Number movie_sound_length(int sound)
{
	return SoundBackend_length(sound);
}

static void movie_sound_sweep(void)
{
	for (int i = 0; i < (int)(sizeof movieVoices / sizeof movieVoices[0]); i++) {
		if (movieVoices[i].active && SoundBackend_finished(movieVoices[i].voice)) {
			SoundBackend_stop(movieVoices[i].voice);
			movieVoices[i].active = false;
		}
	}
}

static const Avm1Sound movieSound = {
	movie_sound_load, movie_sound_play, movie_sound_stop,
	movie_sound_setVolume, movie_sound_setPan,
	movie_sound_finished, movie_sound_position, movie_sound_length
};
#endif
static bool avm1ProfWanted;
static uint32_t stageColor;
static uint32_t lastButtons;
static Number stageAtX, stageAtY; /* the stage's place under the stylus (PortHooks_touchStage) */
static bool lastTouching;
static BitmapData *screen, *stagePicture;
/* Stage3D.present: up to four Stage3D slots; each presented back buffer and its place are
   composited behind the display list every frame (the context keeps the bitmap alive). */
#define STAGE3D_MAX_LAYERS 8
static struct {
	BitmapData *buffer;
	Number x, y;
	bool visible;
} stage3dLayers[STAGE3D_MAX_LAYERS];

static void stage3d_present_slot(BitmapData *backBuffer, Number x, Number y, bool visible, int32_t slot)
{
	if (slot < 0 || slot >= STAGE3D_MAX_LAYERS) {
		return;
	}
	stage3dLayers[slot].buffer = backBuffer;
	stage3dLayers[slot].x = x;
	stage3dLayers[slot].y = y;
	stage3dLayers[slot].visible = visible;
}

static void stage3d_present(BitmapData *backBuffer, Number x, Number y, bool visible)
{
	stage3d_present_slot(backBuffer, x, y, visible, 0);
}

static StereoField stage3dShape;
static bool stage3dBent;

void PortHooks_stage3dShape(const StereoField *shape)
{
	stage3dBent = shape != NULL;
	if (shape != NULL) {
		stage3dShape = *shape;
		Stereo_wanted = true;
	}
}

const StereoField *Port_stage3dShape(void)
{
	return stage3dBent ? &stage3dShape : NULL;
}

static Stage3DLook stage3dLook;

void PortHooks_stage3dLook(Number corners, Number glow, Number threshold)
{
	stage3dLook = (Stage3DLook){(float)corners, (float)glow, (float)threshold};
}

Stage3DLook Port_stage3dLook(void)
{
	return stage3dLook;
}

/* after the background clear, before the display list is drawn over it */
static void stage3d_composite(void)
{
	if (stagePicture == NULL) {
		return;
	}
	for (int i = 0; i < STAGE3D_MAX_LAYERS; i++) {
		BitmapData *buffer = stage3dLayers[i].buffer;
		if (buffer == NULL || !stage3dLayers[i].visible) {
			continue;
		}
		if (Stage3D_hwHasBackBufferHook != NULL && Stage3D_hwHasBackBufferHook(buffer)) {
			continue; /* hardware Stage3D renders directly on the GPU; no 859 KB CPU copy/upload */
		}
		if (stage3dBent) {
			Stereo_field(&stage3dShape);
		}
		BitmapData_copyPixels(stagePicture, buffer,
			Rectangle_new(0, 0, buffer->width, buffer->height),
			Point_new(stage3dLayers[i].x, stage3dLayers[i].y), false);
		if (stage3dBent) {
			Stereo_field(NULL);
		}
	}
}
/* the game's own lower screen (port_hooks.h PortHooks_drawBottom): its CPU picture, and on the GPU path
   the view it is copied into (gpuview.h) */
static BitmapData *bottomPicture, *bottomView;
static bool bottomOwn;
uint32_t PortHooks_frame;
bool PortHooks_layered;
/* a game that shows a part of the stage on the lower screen (PortHooks_bottomStage): its own picture is transparent from
   then on, and starts empty every frame (bottomClear). PC: bottomShot, the two together (frame_N_bottom.png) */
static bool bottomClear, bottomClearMade;
static BitmapData *bottomShot;
/* the mouse moved by the game's port/ (PortHooks_pointer): for the frame after the one it was asked in */
static uint32_t portPointerAt;
static Number portPointerX, portPointerY;
static bool portPointerDown;
static int portWheelDelta;
static bool stage2dLowerOnly;

void PortHooks_pointer(Number x, Number y, bool down)
{
	portPointerAt = PortHooks_frame; /* (bottom_frame counted this frame before drawing; the next Flash_input comes before the next count) */
	portPointerX = x, portPointerY = y, portPointerDown = down;
}

void PortHooks_wheel(int delta)
{
	portWheelDelta += delta;
}

void PortHooks_stage2dLowerOnly(bool on)
{
	stage2dLowerOnly = on;
}

/* the Circle Pad (Flash_circle) */
static float circleX, circleY;
static bool hooksAsked; /* a game's port/ has read the buttons, the Circle Pad or the stylus itself (Flash_hears) */

void Flash_circle(float x, float y)
{
	circleX = x, circleY = y;
}

void PortHooks_circle(Number *x, Number *y)
{
	hooksAsked = true;
	*x = circleX, *y = circleY;
}

bool PortHooks_held(uint32_t button)
{
	hooksAsked = true;
	return (lastButtons & button) != 0;
}

/* the document class's object (PortHooks_document) */
static Any documentObject;

void PortHooks_bottomStage(Number x, Number y, Number w, Number h)
{
	if (w <= 0 || h <= 0) {
		Port_lowerStageW = Port_lowerStageH = 0;
		Port_lowerStageSkip3d = false;
		return;
	}
	Port_lowerStageX = (float)x, Port_lowerStageY = (float)y, Port_lowerStageW = (float)w, Port_lowerStageH = (float)h;
	Port_lowerStageColor = 0xFF000000u | stageColor;
	Port_lowerStageSkip3d = false;
	bottomClear = true;
}

void PortHooks_bottomStage2d(Number x, Number y, Number w, Number h)
{
	PortHooks_bottomStage(x, y, w, h);
	if (w > 0 && h > 0) {
		Port_lowerStageColor = 0xFF141820u;
		Port_lowerStageSkip3d = true;
	}
}

/* ---- PortHooks_lens. The sizes are the lower screen's: a part of the stage w wide is shown 320 / w times as large */

static struct {
	bool made;
	Number zoom, x, y;             /* wanted: 1 = the whole stage; the part's middle */
	Number shownZoom, shownX, shownY;
	Number closeZoom, closeX, closeY; /* where L and R go back to */
	Number touchX, touchY;
	Number map;                    /* the map is seen: 1 .. 0 */
	uint32_t buttons;
	int touchFrames;
} lens;

static Number lens_within(Number v, Number low, Number high)
{
	return low > high ? (low + high) / 2 : v < low ? low : v > high ? high : v;
}

/* the width of the part that shows the whole stage */
static Number lens_whole(void)
{
	return fmax((Number)Flash_stageW, (Number)Flash_stageH * FLASH_BOTTOM_W / FLASH_BOTTOM_H);
}

static void lens_part(Number zoom, Number x, Number y, Rectangle *out)
{
	out->width = lens_whole() / zoom;
	out->height = out->width * FLASH_BOTTOM_H / FLASH_BOTTOM_W;
	out->x = lens_within(x, out->width / 2, Flash_stageW - out->width / 2) - out->width / 2;
	out->y = lens_within(y, out->height / 2, Flash_stageH - out->height / 2) - out->height / 2;
}

void PortHooks_lensPart(Number *x, Number *y, Number *w, Number *h)
{
	Rectangle r;
	lens_part(lens.made ? lens.shownZoom : 1, lens.shownX, lens.shownY, &r);
	*x = r.x, *y = r.y, *w = r.width, *h = r.height;
}

void PortHooks_lens(BitmapData *dst, Number most, bool active)
{
	const uint32_t IN = PORT_BTN_DPAD_UP | PORT_BTN_X, OUT = PORT_BTN_DPAD_DOWN | PORT_BTN_B, SWITCH = PORT_BTN_L | PORT_BTN_R;
	Number dt = 1 / Flash_frameRate(), sx = 0, sy = 0;
	if (!lens.made) {
		memset(&lens, 0, sizeof lens);
		lens.made = true;
		lens.zoom = lens.shownZoom = 1;
		lens.closeZoom = fmin(most, 2);
		lens.x = lens.shownX = lens.closeX = lens.touchX = Flash_stageW / 2.0;
		lens.y = lens.shownY = lens.closeY = lens.touchY = Flash_stageH / 2.0;
	}
	uint32_t held = active ? lastButtons : 0, pressed = held & ~lens.buttons;
	lens.buttons = active ? lastButtons : ~(uint32_t)0; /* (a button held from before is not pressed when it is active again) */
	if (active) {
		PortHooks_circle(&sx, &sy);
		sx += ((held & PORT_BTN_CSTICK_RIGHT) != 0) - ((held & PORT_BTN_CSTICK_LEFT) != 0);
		sy += ((held & PORT_BTN_CSTICK_UP) != 0) - ((held & PORT_BTN_CSTICK_DOWN) != 0);
		sx = lens_within(sx, -1, 1), sy = lens_within(sy, -1, 1);
	}
	Number before = lens.zoom;
	if ((held & (IN | OUT)) != 0) {
		if ((held & IN) != 0 && lens.zoom <= 1.001) { /* it begins at the place touched last */
			lens.x = lens.touchX, lens.y = lens.touchY;
		}
		lens.zoom *= pow((held & IN) != 0 ? 3.0 : 1 / 3.0, dt);
	} else if ((pressed & PORT_BTN_Y) != 0 || ((pressed & SWITCH) != 0 && lens.zoom > 1.001)) {
		if (lens.zoom > 1.001) {
			lens.closeZoom = lens.zoom, lens.closeX = lens.x, lens.closeY = lens.y;
		}
		lens.zoom = 1;
	} else if ((pressed & SWITCH) != 0) {
		lens.zoom = lens.closeZoom, lens.x = lens.closeX, lens.y = lens.closeY;
	}
	lens.zoom = lens_within(lens.zoom, 1, most);
	Number pace = lens_whole() / lens.zoom * dt;
	lens.x += sx * pace, lens.y -= sy * pace;
	Rectangle goal;
	lens_part(lens.zoom, lens.x, lens.y, &goal);
	if (lens.zoom > 1.001) { /* (the whole has no middle of its own: the place is kept for the way back) */
		lens.x = goal.x + goal.width / 2, lens.y = goal.y + goal.height / 2;
	}
	/* it follows softly, and arrives */
	Number follow = 1 - exp(-14 * dt);
	lens.shownZoom += (lens.zoom - lens.shownZoom) * follow;
	lens.shownX += (goal.x + goal.width / 2 - lens.shownX) * follow;
	lens.shownY += (goal.y + goal.height / 2 - lens.shownY) * follow;
	if (fabs(lens.zoom - lens.shownZoom) < 0.002) {
		lens.shownZoom = lens.zoom;
	}
	if (fabs(goal.x + goal.width / 2 - lens.shownX) + fabs(goal.y + goal.height / 2 - lens.shownY) < 0.2) {
		lens.shownX = goal.x + goal.width / 2, lens.shownY = goal.y + goal.height / 2;
	}
	Rectangle r;
	lens_part(lens.shownZoom, lens.shownX, lens.shownY, &r);
	PortHooks_bottomStage(r.x, r.y, r.width, r.height);
	if (PortHooks_touchStage(0, 0, FLASH_BOTTOM_W, FLASH_BOTTOM_H, r.x, r.y, r.width, r.height)) {
		lens.touchX = lens_within(stageAtX, 0, Flash_stageW), lens.touchY = lens_within(stageAtY, 0, Flash_stageH);
	}
	/* the map: where the part is, while it moves and a moment after */
	bool moves = lens.zoom != before || lens.shownZoom != lens.zoom || (lens.zoom > 1.001 && (sx != 0 || sy != 0));
	lens.map = moves ? 1.6 : lens.map - dt;
	if (lens.map > 0 && lens.shownZoom > 1.02) {
		uint32_t a = (uint32_t)(0xC0 * fmin(lens.map * 2, 1));
		int w = 56, h = (int)(56.0 * Flash_stageH / Flash_stageW + 0.5), x = FLASH_BOTTOM_W - w - 6, y = FLASH_BOTTOM_H - h - 6;
		Number k = (Number)w / Flash_stageW;
		int l = (int)(fmax(r.x, 0) * k), t = (int)(fmax(r.y, 0) * k), pw = (int)(r.width * k + 0.5), ph = (int)(r.height * k + 0.5);
		pw = l + pw > w ? w - l : pw, ph = t + ph > h ? h - t : ph;
		PortHooks_rect(dst, x - 1, y - 1, w + 2, h + 2, a * 2 / 3 << 24);
		PortHooks_rect(dst, x + l, y + t, pw, ph, a / 2 << 24 | 0xFFFFFF);
	}
}

Any PortHooks_document(void)
{
	return documentObject;
}

/* ---------------------------------------------------------------- AVM1 movie variables (port_hooks.h) */

bool PortHooks_movieVar(const char *name, Any *out)
{
#ifdef FLASH_AVM1_PLAYER
	if (movieVM == NULL || movieRoot.tag != ANY_T_OBJ) {
		return false;
	}
	/* the root clip's own variables: its dict directly (Avm1_getMemberName would resolve DisplayObject
	   properties such as _currentframe from the display object instead of the movie's value) */
	Any v = Dict_get(movieRoot.u.p, any_str(name));
	if (v.tag == ANY_T_UNDEF) {
		return false;
	}
	if (out != NULL) {
		*out = v;
	}
	return true;
#else
	(void)name, (void)out;
	return false;
#endif
}

bool PortHooks_movieDepth(const char *name, Number depth)
{
#ifdef FLASH_AVM1_PLAYER
	Any clip, shown;
	if (!PortHooks_movieVar(name, &clip) || (shown = Avm1_displayOf(clip)).tag != ANY_T_OBJ || shown.u.p == NULL ||
		!dyn_has(shown, any_str("stereoDepth"))) {
		return false;
	}
	dyn_set(shown, "stereoDepth", any_num(depth));
	return true;
#else
	(void)name, (void)depth;
	return false;
#endif
}

void PortHooks_movieSet(const char *name, Any value)
{
#ifdef FLASH_AVM1_PLAYER
	if (movieVM == NULL || movieRoot.tag != ANY_T_OBJ) {
		return;
	}
	Avm1_setMemberName(movieRoot, name, value);
#else
	(void)name, (void)value;
#endif
}

bool PortHooks_movieMember(Any object, const char *name, Any *out)
{
#ifdef FLASH_AVM1_PLAYER
	if (object.tag != ANY_T_OBJ || object.u.p == NULL) {
		return false;
	}
	Any v = Avm1_getMemberName(object, name);
	if (v.tag == ANY_T_UNDEF) {
		return false;
	}
	if (out != NULL) {
		*out = v;
	}
	return true;
#else
	(void)object, (void)name, (void)out;
	return false;
#endif
}

bool PortHooks_movieOwner(const char *name, Any *out)
{
#ifdef FLASH_AVM1_PLAYER
	if (movieVM == NULL || movieRoot.tag != ANY_T_OBJ) {
		return false;
	}
	Any clip = Avm1_ownerOf(movieRoot, name);
	if (clip.tag == ANY_T_UNDEF) {
		return false;
	}
	if (out != NULL) {
		*out = clip;
	}
	return true;
#else
	(void)name, (void)out;
	return false;
#endif
}

void PortHooks_movieSetMember(Any object, const char *name, Any value)
{
#ifdef FLASH_AVM1_PLAYER
	if (object.tag == ANY_T_OBJ && object.u.p != NULL) {
		Avm1_setMemberName(object, name, value);
	}
#else
	(void)object, (void)name, (void)value;
#endif
}

bool PortHooks_movieCall(const char *name, int argc, const Any *args, Any *out)
{
#ifdef FLASH_AVM1_PLAYER
	Any fn = movieRoot.tag == ANY_T_OBJ ? Avm1_getMemberName(movieRoot, name) : ANY_UNDEF;
	return fn.tag != ANY_T_UNDEF && fn.tag != ANY_T_NULL && PortHooks_movieCallOn(movieRoot, name, argc, args, out);
#else
	(void)name, (void)argc, (void)args, (void)out;
	return false;
#endif
}

bool PortHooks_movieCallOn(Any object, const char *name, int argc, const Any *args, Any *out)
{
#ifdef FLASH_AVM1_PLAYER
	if (movieVM == NULL || object.tag != ANY_T_OBJ || object.u.p == NULL) {
		return false;
	}
	Any r = ANY_UNDEF;
	if (!Avm1_callMethodArgs(movieVM, object, name, argc, args, &r)) {
		return false;
	}
	if (out != NULL) {
		*out = r;
	}
	return true;
#else
	(void)object, (void)name, (void)argc, (void)args, (void)out;
	return false;
#endif
}

/* ---------------------------------------------------------------- the language (port/lang) */

static int languageNow, languageChosen; /* indexes in Flash_game.languages: the running one, the one chosen */
static bool languageSaveFailed;
static bool restartWanted; /* a language was chosen: the game starts again before the next frame (restart_game) */
static const char *documentName; /* Flash_init's: the game's start again */
static Number documentRate;
static bool start_document(void);
/* ---- PortHooks_setting: "name value" lines */
#define SETTINGS_FILE "flashporter_settings"
#define SETTINGS_MOST 16
static struct { char name[32]; int value; } settings[SETTINGS_MOST];
static int settingCount = -1; /* not read yet */

static int setting_find(const char *name)
{
	if (settingCount < 0) {
		settingCount = 0;
		const char *text = NativeFile_readData(SETTINGS_FILE);
		int used = 0;
		while (text != NULL && settingCount < SETTINGS_MOST &&
			sscanf(text, "%31s %d%n", settings[settingCount].name, &settings[settingCount].value, &used) == 2) {
			settingCount++;
			text += used;
		}
	}
	for (int i = 0; i < settingCount; i++) {
		if (strcmp(settings[i].name, name) == 0) {
			return i;
		}
	}
	return -1;
}

int PortHooks_setting(const char *name, int otherwise)
{
	int i = setting_find(name);
	return i >= 0 ? settings[i].value : otherwise;
}

bool PortHooks_saveSetting(const char *name, int value)
{
	int i = setting_find(name);
	if (i < 0) {
		if (settingCount >= SETTINGS_MOST || name[0] == 0 || strlen(name) >= sizeof settings[0].name || strpbrk(name, " \t\r\n") != NULL) {
			return false;
		}
		i = settingCount++;
		strcpy(settings[i].name, name);
	} else if (settings[i].value == value) {
		return true;
	}
	settings[i].value = value;
	char text[SETTINGS_MOST * 48];
	size_t n = 0;
	for (int k = 0; k < settingCount; k++) {
		int wrote = snprintf(text + n, sizeof text - n, "%s %d\n", settings[k].name, settings[k].value);
		if (wrote < 0 || (size_t)wrote >= sizeof text - n) { /* (never: a line is at most 44 of its 48 bytes) */
			return false;
		}
		n += (size_t)wrote;
	}
	return NativeFile_writeData(SETTINGS_FILE, text);
}

void PortHooks_volumes(Number music, Number effects)
{
	if (music != FlashMediaBackend_musicVolume || effects != FlashMediaBackend_effectsVolume) {
		FlashMediaBackend_musicVolume = music, FlashMediaBackend_effectsVolume = effects;
		FlashMediaBackend_refreshMix();
	}
}

float Port_stereoStrength = 1;
void PortHooks_stereoStrength(Number times)
{
	Port_stereoStrength = (float)times;
}

#define LANGUAGE_FILE "flashporter_language" /* in the game's data folder: the code of the language chosen */

int PortHooks_languageCount(void)
{
	int n = 0;
	for (const char *const *l = Flash_game.languages; l != NULL && l[0] != NULL; l += 2) {
		n++;
	}
	return n;
}

const char *PortHooks_languageCode(int i)
{
	return i >= 0 && i < PortHooks_languageCount() ? Flash_game.languages[2 * i] : "en";
}

const char *PortHooks_languageName(int i)
{
	return i >= 0 && i < PortHooks_languageCount() ? Flash_game.languages[2 * i + 1] : "English";
}

int PortHooks_language(void)
{
	return languageNow;
}

int PortHooks_languageChosen(void)
{
	return languageChosen;
}

static void load_language_table(int slot, const char *code)
{
	char path[128];
	snprintf(path, sizeof path, "lang/%s.txt", code);
	NativeText_setTable(slot, NativeFile_read(path)); /* no file: an empty slot */
}

bool Flash_consoleWording = true;

/* the tables of the running language (as3rt.h NativeText_lang looks in slot 1, then 0, then takes the code's text). On a
   console: slot 0 the console's English (en.json, read once at the start), slot 1 the chosen language. Without the
   console's wording (Flash_consoleWording false): slot 0 the chosen language (none for English: the game's own) and
   slot 1 its "keyboard" wording (lang/<code>.keyboard.txt, port.py lang_assets), which comes first */
static void load_tables(bool start)
{
	const char *code = PortHooks_languageCode(languageNow);
	if (Flash_consoleWording) {
		if (start) {
			load_language_table(0, "en"); /* the console's wording of the game's own texts */
		}
		if (languageNow != 0) {
			load_language_table(1, code);
		} else {
			NativeText_setTable(1, NULL);
		}
		return;
	}
	if (strcmp(code, "en") != 0) {
		load_language_table(0, code);
	} else {
		NativeText_setTable(0, NULL); /* the game's own English */
	}
	char keyboard[32];
	snprintf(keyboard, sizeof keyboard, "%s.keyboard", code);
	load_language_table(1, keyboard);
}

/* the running language's folder for the game's files (as3_embed_path): none for English without the console's wording,
   whose copies there (lang/en/: a picture with "Press A" on it) are the console's wording too */
static void use_language(void)
{
	const char *code = PortHooks_languageCode(languageNow);
	NativeText_useLanguage(!Flash_consoleWording && strcmp(code, "en") == 0 ? "" : code);
}

void PortHooks_startLanguage(void)
{
	int count = PortHooks_languageCount();
	languageNow = 0;
	if (count == 0) {
		return;
	}
	const char *saved = NativeFile_readData(LANGUAGE_FILE);
	for (int i = 0; saved != NULL && i < count; i++) {
		size_t n = strlen(PortHooks_languageCode(i));
		if (strncmp(saved, PortHooks_languageCode(i), n) == 0 && (saved[n] == 0 || saved[n] == '\n' || saved[n] == '\r')) {
			languageNow = i;
		}
	}
	languageChosen = languageNow;
	use_language();
	load_tables(true);
}

bool PortHooks_chooseLanguage(int i)
{
	if (i < 0 || i >= PortHooks_languageCount()) {
		return false;
	}
	char text[16];
	snprintf(text, sizeof text, "%s\n", PortHooks_languageCode(i));
	languageSaveFailed = !NativeFile_writeData(LANGUAGE_FILE, text);
	languageChosen = i;
	restartWanted = languageChosen != languageNow; /* restart_game, before the next frame (saved or not) */
	return !languageSaveFailed;
}

/* "Touch the language to change to it", in that language (the one the player reads while choosing) */
static const char *apply_text(const char *code)
{
	if (strcmp(code, "fr") == 0) {
		return "Touchez la langue pour la choisir";
	}
	if (strcmp(code, "tr") == 0) {
		return "De\304\237i\305\237tirmek i\303\247in dile dokun";
	}
	return "Touch the language to change to it";
}

int PortHooks_languagePicker(BitmapData *dst, int x, int y, int w, int h)
{
	static int held = -1;  /* the part touched in the last picture: a touch acts once, not once a picture */
	static int shown = -1; /* the language whose name is shown: the arrows step it, the game is not started again
	                          for each one passed (three languages: en -> fr went through tr) */
	int count = PortHooks_languageCount();
	if (count < 2) {
		return 0;
	}
	if (shown < 0 || shown >= count) {
		shown = languageNow;
	}
	int gap = 4, aw = h + 8, nw = w - 2 * (aw + gap);
	int drawn = shown; /* the name in this picture: the line under it in the same language, also when an arrow is touched */
	bool other = shown != languageNow;
	bool back = PortHooks_button(dst, x, y, aw, h, "lang:back", "<", false);
	bool name = PortHooks_button(dst, x + aw + gap, y, nw, h, "lang:name", PortHooks_languageName(shown), other);
	bool next = PortHooks_button(dst, x + w - aw, y, aw, h, "lang:next", ">", false);
	int touched = back ? 0 : name ? 1 : next ? 2 : -1;
	if (touched >= 0 && touched != held) {
		if (touched == 1) {
			if (other) {
				PortHooks_chooseLanguage(shown); /* saved; the game starts again in it before the next frame */
			}
		} else {
			shown = (shown + (touched == 0 ? count - 1 : 1)) % count;
		}
	}
	held = touched;
	if (languageSaveFailed) {
		PortHooks_text(dst, x, y + h + 2, w, "The choice could not be saved", 8, 0xFFFF8080u, "center", NULL);
	} else if (other && !restartWanted) {
		PortHooks_text(dst, x, y + h + 2, w, apply_text(PortHooks_languageCode(drawn)), 8, 0xFFFFFF80u, "center", NULL);
	}
	return h + 12;
}
uint64_t Flash_bottomUs;
uint64_t (*Flash_partsClock)(void);
uint64_t Flash_parts[FLASH_PARTS];

bool Flash_gpu, Flash_gpuReference;
/* what the GPU player reads (platform/common/gpuview.h) */
PortView Port_views[PORT_MAX_VIEWS];
int Port_viewCount, Port_sceneW, Port_sceneH;
float Port_sceneScale = 1.0f, Port_sceneOffX, Port_sceneOffY;
bool Port_stereo, Port_windowed, Port_tall;
int Port_windowX, Port_windowY, Port_windowW, Port_windowH;
float Port_mirrorScale, Port_mirrorX, Port_mirrorY;
float Port_lowerStageX, Port_lowerStageY, Port_lowerStageW, Port_lowerStageH;
uint32_t Port_lowerStageColor = 0xFF000000u;
bool Port_lowerStageSkip3d;
bool PortHooks_upperOnly;
/* the PC draws the stage's part on the lower screen again (Flash_bottom), without the top screen's only draws */
static bool lowerPass;

bool PortHooks_upperWas(void)
{
	return Gpu_upperOnly;
}

bool PortHooks_upperBegin(void)
{
	if (PortHooks_upperOnly && lowerPass) {
		return true;
	}
	Gpu_upperOnly = Gpu_upperOnly || PortHooks_upperOnly;
	return false;
}

void PortHooks_upperEnd(bool was)
{
	Gpu_upperOnly = was;
}
void (*Flash_noteHook)(const char *line);

void Port_note(const char *text)
{
	if (Flash_noteHook) {
		Flash_noteHook(text);
	} else {
		fprintf(stderr, "%s\n", text);
	}
}

static const As3Class *Flash_neededClass(const char *name)
{
	const As3Class *k = as3_class_named(name);
	if (k == NULL) {
		fprintf(stderr, "flash port: the program has no class %s\n", name);
	}
	return k;
}

static Any make(const char *name, int argc, const Any *argv)
{
	const As3Class *k = Flash_neededClass(name);
	return k != NULL ? as3_newv(k, argc, argv) : ANY_NULL;
}

static bool let_go_of_pictures(int step);
bool (*Flash_lentHook)(bool all);
bool Flash_init(const char *documentClass, int stageWidth, int stageHeight, uint32_t color, Number frameRate)
{
	/* a Flash program never frees memory itself: the collector is always on (as3/as3gc.c) */
	as3_gc_enabled = true;
	as3_gc_last_hook = let_go_of_pictures;
	BitmapData_storeBegin();
	As3_stepHook = Port_note; /* as2c --trace: a line before each statement of the traced functions */
	As3_noteHook = Flash_noteHook; /* as3_report: also in runtime.log on the 3DS (NULL on the PC: stderr only) */
	PortHooks_startLanguage();
	As3_gameTablesInit();
	if (Flash_game.keys != NULL) {
		int n = 0;
		for (; n < FLASH_MAX_KEYS - 1 && Flash_game.keys[n].button; n++)
			Flash_keyMap[n] = Flash_game.keys[n];
		Flash_keyMap[n] = (FlashKey){0, 0};
	}
	Flash_stageW = stageWidth;
	Flash_stageH = stageHeight;
	stageColor = color;
	documentName = documentClass;
	documentRate = frameRate;
	/* the statics as they are before the game's first line: a language chosen starts the game again from them */
	as3_statics_keep();
	if (Flash_gpu) {
		/* the GPU path: the stage picture is the recorded screen (DisplayObject.layerTarget: what is
		   drawn pixel by pixel goes into it through small layer bitmaps) */
		stagePicture = BitmapData_new(stageWidth, stageHeight, false, 0xFF000000u | color);
		Gpu_autoSurfaces = true;
#ifdef __3DS__
		Gpu_maskLayers = true;
		Gpu_surfaceFilters = true;
#endif
		Gpu_noteHook = Port_note;
	}
	Stage3D_presentHook = stage3d_present; /* Stage3D.present draws into the stage picture */
	Stage3D_presentSlotHook = stage3d_present_slot;
	return start_document();
}

/* the stage and the document class on it: the game's start (Flash_init, and again for a language chosen) */
static bool start_document(void)
{
	NativeSocket_allowed = Flash_game.network;
	NativeCapture_allowed = Flash_game.capture;
	/* before the stage: making it makes the SWF's LoaderInfo, which takes the address */
	if (Flash_game.url != NULL) {
		dyn_set(any_class(Flash_neededClass("LoaderInfo")), "gameUrl", any_str(Flash_game.url));
	}
	stage = make("Stage", 2, (Any[]){any_num(Flash_stageW), any_num(Flash_stageH)});
	if (stage.tag != ANY_T_OBJ) {
		return false;
	}
	dyn_set(stage, "color", any_num(stageColor));
	dyn_set(stage, "frameRate", any_num(documentRate));
	/* a game with a timeline (port.json "timeline"): its SwfSymbols hooks the SWF's symbols in when it is first
	   used, which is here, before the first object is made; also at a new start in the same program */
	const As3Class *symbols = as3_class_named("SwfSymbols");
	if (symbols != NULL) {
		as3_newv(symbols, 0, NULL);
	}
	/* the document class is made on the stage: `stage` works in its constructor (Flash) */
	const As3Class *display = Flash_neededClass("DisplayObject");
	if (display == NULL) {
		return false;
	}
	dyn_set(any_class(display), "adoptingStage", stage);
	const As3Class *docClass = Flash_neededClass(documentName);
	if (docClass == NULL) {
		return false;
	}
	dyn_set(any_class(display), "adoptingClass", any_class(docClass));
	if (Flash_gpu) {
		dyn_set(any_class(display), "layerTarget", any_raw(stagePicture));
	}
	Any doc = as3_newv(docClass, 0, NULL);
	documentObject = doc;
	if (doc.tag == ANY_T_OBJ) {
		/* the document class's own ADDED_TO_STAGE, after its constructor (DisplayObjectContainer.documentReady) */
		dyn_set(any_class(display), "adoptingStage", ANY_NULL);
		dyn_set(any_class(display), "adoptingClass", ANY_NULL);
		dyn_callv(stage, "documentReady", 1, &doc);
	}
#ifdef FLASH_AVM1_PLAYER
	if (doc.tag == ANY_T_OBJ) {
		movieVM = Avm1_new();
		if (avm1ProfWanted) {
			Avm1_profEnable(movieVM, true);
		}
		movieVM->program = getenv("FLASH_AVM1_INTERP") ? NULL : &avm1_program;
		movieVM->movieBytes = avm1_movieBytes;
		movieVM->url = Flash_game.url;
		Avm1_swfVersion = avm1_swfVersion;
		Avm1_spellings = avm1_spellings;
		Avm1_spellingCount = avm1_spellingCount;
		Avm1_anyCase = avm1_anyCase;
		if (avm1_bgColor >= 0) {
			stageColor = (uint32_t)avm1_bgColor & 0xFFFFFFu;
			dyn_set(stage, "color", any_num(stageColor));
		}
		movieVM->picture = movie_picture;
		movieVM->soon = movie_soon;
		movieVM->renewSoon = movie_renew; /* SwfCharacter.soon coalesces imminent placements. */
		movieVM->keyDown = movie_key;
		movieVM->sound = &movieSound;
		Avm1Movie_ownMouse(true);
		Avm1Movie_setButtons(movieVM, avm1_buttons, avm1_buttonCount);
		Avm1Movie_setSymbols(movieVM, avm1_symbols, avm1_symbolCount);
		Avm1Movie_setTextVars(movieVM, avm1_textVars, avm1_textVarCount);
		Avm1Movie_setLoads(movieVM, avm1_loads, avm1_loadCount);
		for (int i = 0; i < avm1_loadCount; i++) {
			SwfTimeline_addMovie(avm1_loads[i]->number, avm1_loads[i]->folder, ANY_NULL, ANY_NULL);
		}
		Avm1_setStage(movieVM, (int)any_to_num(dyn_get(stage, "stageWidth")), (int)any_to_num(dyn_get(stage, "stageHeight")));
		movieKeyCount = 0;
		movieRoot = Avm1Movie_new(movieVM, avm1_clips, avm1_clipCount);
		if (movieRoot.tag != ANY_T_OBJ) {
			return false;
		}
		Any displayRoot = Dict_get(movieRoot.u.p, any_str("@display"));
		if (displayRoot.tag != ANY_T_OBJ) {
			return false;
		}
		dyn_callv(doc, "addChild", 1, &displayRoot);
		movieTime = 0;
		movieMouse = 0;
	}
	movie_sound_sweep();
#endif
	dyn_set(any_class(display), "adoptingStage", ANY_NULL);
	dyn_set(any_class(display), "adoptingClass", ANY_NULL);
	return doc.tag == ANY_T_OBJ;
}

/* the character a key gives without shift (KeyboardEvent.charCode) */
static uint32_t char_code(uint32_t keyCode)
{
	if (keyCode >= 65 && keyCode <= 90) {
		return keyCode + 32;
	}
	if ((keyCode >= 48 && keyCode <= 57) || keyCode == 32 || keyCode == 13 || keyCode == 27 || keyCode == 8 || keyCode == 9) {
		return keyCode;
	}
	return 0;
}

static void key_event(const char *type, uint32_t keyCode, uint32_t charCode)
{
#ifdef FLASH_AVM1_PLAYER
	if (movieKeyCount < (int)(sizeof movieKeys / sizeof *movieKeys)) {
		movieKeys[movieKeyCount].code = keyCode;
		movieKeys[movieKeyCount].chr = charCode;
		movieKeys[movieKeyCount++].down = strcmp(type, "keyDown") == 0;
	}
#endif
	Any ev = make("KeyboardEvent", 5, (Any[]){any_str(type), any_bool(true), any_bool(false), any_num(charCode), any_num(keyCode)});
	Any focus = dyn_get(stage, "focus");
	Any target = focus.tag == ANY_T_OBJ ? focus : stage;
	dyn_callv(target, "dispatchEvent", 1, &ev);
}

/* the object a mouse event at (x, y) goes to: the top-most one there (DisplayObjectContainer.
   mouseTargetAt), else the stage; the event bubbles up to the stage from it (Flixel listens there) */
static Any mouse_target(Number x, Number y)
{
	Any t = dyn_callv(stage, "mouseTargetAt", 2, (Any[]){any_num(x), any_num(y)});
	return t.tag == ANY_T_OBJ ? t : stage;
}

static void mouse_event_to(Any target, const char *type, Number x, Number y, bool down, bool bubbles, Any related)
{
	Any local = dyn_callv(target, "globalToLocal", 1, (Any[]){any_point(Point_alloc(x, y))});
	Any lx = local.tag == ANY_T_OBJ || local.tag == ANY_T_POINT ? dyn_get(local, "x") : any_num(x);
	Any ly = local.tag == ANY_T_OBJ || local.tag == ANY_T_POINT ? dyn_get(local, "y") : any_num(y);
	static int log = -1;
	if (log < 0) {
		log = getenv("FLASH_MOUSE_LOG") != NULL;
	}
	if (log && (strcmp(type, "mouseDown") == 0 || strcmp(type, "mouseUp") == 0 || strcmp(type, "click") == 0)) { /* diagnosis: what a touch reaches */
		fprintf(stderr, "frame %u %s %.0f,%.0f:", (unsigned)PortHooks_frame, type, x, y);
		for (Any o = target; o.tag == ANY_T_OBJ; o = OverTarget_parent(o)) {
			fprintf(stderr, " %s(%s)", any_className(o), dyn_has(o, any_str("name")) ? any_to_str(dyn_get(o, "name")) : "");
		}
		fprintf(stderr, "\n");
	}
	Any ev = make("MouseEvent", 5, (Any[]){any_str(type), any_bool(bubbles), any_bool(false), lx, ly});
	dyn_set(ev, "stageX", any_num(x));
	dyn_set(ev, "stageY", any_num(y));
	dyn_set(ev, "buttonDown", any_bool(down));
	if (related.tag == ANY_T_OBJ) {
		dyn_set(ev, "relatedObject", related);
	}
	dyn_callv(target, "dispatchEvent", 1, &ev);
}

static void mouse_event(Any target, const char *type, Number x, Number y, bool down)
{
	mouse_event_to(target, type, x, y, down, true, ANY_NULL);
}

/* the stylus as a TouchEvent, for a program that asked for them (Multitouch.inputMode; flash/ui/Multitouch.as) */
static void touch_event(Any target, const char *type, Number x, Number y)
{
	const As3Class *touches = as3_class_named("Multitouch");
	if (touches != NULL && target.tag == ANY_T_OBJ) {
		dyn_callv(any_class(touches), "sendTouch", 4, (Any[]){target, any_str(type), any_num(x), any_num(y)});
	}
}

static Any downTarget;  /* the object the stylus went down on: CLICK only when it comes up on it too */
static Any overTarget;  /* the object the mouse is over (not the stage), else null */
static Number lastX, lastY;
static bool pointerSet; /* pen.x / pen.y are where the stylus was; before that the middle of the stage */
static Pen pen;         /* the stylus as a mouse; its place is the pointer (for a mouse-button key line without a label) */

/* the mouse has moved to (x, y), over `now` (mouse_target: the stage where nothing is): mouseOut and rollOut to what it
   left, mouseOver and rollOver to what it is over now (Flash's order; roll* go to each object that is left or entered
   with its children, and do not bubble). Nothing sent these before 2026-12-03. */
static void mouse_over(Any now, Number x, Number y, bool down)
{
	if (now.tag != ANY_T_OBJ || now.u.p == stage.u.p) {
		now = ANY_NULL;
	}
	OverTarget_keep(&overTarget, stage);
	Any was = overTarget;
	if ((was.tag == ANY_T_OBJ ? was.u.p : NULL) == (now.tag == ANY_T_OBJ ? now.u.p : NULL)) {
		return;
	}
	overTarget = now;
	if (was.tag == ANY_T_OBJ) {
		mouse_event_to(was, "mouseOut", x, y, down, true, now);
		for (Any o = was; o.tag == ANY_T_OBJ && o.u.p != stage.u.p && !OverTarget_inside(now, o); o = OverTarget_parent(o))
			mouse_event_to(o, "rollOut", x, y, down, false, now);
	}
	if (now.tag == ANY_T_OBJ) {
		mouse_event_to(now, "mouseOver", x, y, down, true, was);
		for (Any o = now; o.tag == ANY_T_OBJ && o.u.p != stage.u.p && !OverTarget_inside(was, o); o = OverTarget_parent(o))
			mouse_event_to(o, "rollOver", x, y, down, false, was);
	}
}

/* is a touch that begins now a click when it ends (port.json "touch")? */
static bool click_on_release(void)
{
	const char *const *n = Flash_game.clickOnRelease;
	if (n == NULL) {
		return false;
	}
	Any s = PortHooks_state();
	for (; *n != NULL; n++) {
		const As3Class *k = as3_class_named(*n);
		if (strcmp(*n, "*") == 0 || (k != NULL && s.tag == ANY_T_OBJ && as3_is(s.u.p, k))) {
			return true;
		}
	}
	return false;
}

uint32_t Flash_stateHash(void)
{
	uint32_t h = 2166136261u ^ Math_random_where();
	Any s = PortHooks_state();
	const char *name = s.tag == ANY_T_OBJ ? any_className(s) : NULL;
	for (; name != NULL && *name; name++)
		h = (h ^ (uint8_t)*name) * 16777619u;
	return h;
}

/* flash.h PORT_STATE: the state object when it is of this class (the state itself is the game's hook) */
void *PortHooks_stateOf(const As3Class *klass)
{
	Any state = PortHooks_state();
	if (state.tag != ANY_T_OBJ || state.u.p == NULL || !as3_is(state.u.p, klass)) {
		return NULL;
	}
	return state.u.p;
}

/* does a key line count now: no state, or FlxG.state is of its class */
static bool line_active(const FlashKey *k)
{
	if (k->state == NULL) {
		return true;
	}
	const As3Class *klass = as3_class_named(k->state);
	Any s = PortHooks_state();
	return klass != NULL && s.tag == ANY_T_OBJ && as3_is(s.u.p, klass);
}

static Any member(Any o, const char *name)
{
	return (o.tag == ANY_T_OBJ || o.tag == ANY_T_CLASS) && dyn_has(o, any_str(name)) ? dyn_get(o, name) : ANY_UNDEF;
}

static Number num_member(Any o, const char *name, Number otherwise)
{
	Any v = member(o, name);
	return v.tag == ANY_T_NUM ? v.u.n : otherwise;
}

/* a Flixel button (an object whose `label` has this `text`) in the group tree under o (`members`) */
static Any find_button(Any o, const char *label, int depth)
{
	if (o.tag != ANY_T_OBJ || depth > 8) {
		return ANY_NULL;
	}
	Any l = member(o, "label");
	if (l.tag == ANY_T_OBJ) {
		Any text = member(l, "text");
		if (text.tag == ANY_T_STR && as3_streq(text.u.s, label)) {
			return o;
		}
	}
	Any m = member(o, "members");
	if (m.tag == ANY_T_OBJ && as3_is_list_class(((const As3Object *)m.u.p)->klass)) {
		As3List *list = m.u.p;
		for (int32_t i = 0; i < list->length; i++) {
			Any b = find_button(LIST_AT(list, i), label, depth + 1);
			if (b.tag == ANY_T_OBJ) {
				return b;
			}
		}
	}
	return ANY_NULL;
}

/* where on the stage the middle of the Flixel button with this label is; false when there is none */
static bool button_point(const char *label, Number *x, Number *y)
{
	Any b = find_button(PortHooks_state(), label, 0);
	if (b.tag != ANY_T_OBJ) {
		return false;
	}
	Number gameW = PortHooks_stageWidth();
	if (gameW <= 0) {
		gameW = Flash_stageW;
	}
	Number zoom = Flash_stageW / gameW;
	Any camera = PortHooks_camera();
	Any scroll = camera.tag == ANY_T_OBJ ? member(camera, "scroll") : ANY_UNDEF;
	Any factor = member(b, "scrollFactor");
	Number sx = num_member(scroll, "x", 0) * num_member(factor, "x", 1), sy = num_member(scroll, "y", 0) * num_member(factor, "y", 1);
	*x = (num_member(b, "x", 0) - sx + num_member(b, "width", 0) / 2) * zoom;
	*y = (num_member(b, "y", 0) - sy + num_member(b, "height", 0) / 2) * zoom;
	return true;
}

/* is keyCode down with these buttons: any line of it that counts now. label: the line's label
   (FLASH_KEY_MOUSE lines) */
static bool key_down(uint32_t buttons, uint32_t keyCode, const char **label)
{
	for (int i = 0; i < FLASH_MAX_KEYS && Flash_keyMap[i].button; i++)
		if (Flash_keyMap[i].keyCode == keyCode && (buttons & Flash_keyMap[i].button) && line_active(&Flash_keyMap[i])) {
			if (label) {
				*label = Flash_keyMap[i].label;
			}
			return true;
		}
	return false;
}

/* the touch buttons of the game's own lower screen (PortHooks_touchArea): those of its last picture, and the label of
   the one that is touched */
enum { MAX_AREAS = 64 };
static struct Area { int x, y, w, h; char label[64]; bool stage; Number sx, sy, sw, sh; } areas[MAX_AREAS];
static int areaCount;
static char areaDown[64];
/* the touch is on a part of the game's own lower screen that stands for a part of the stage (PortHooks_touchStage): as it
   was when the touch began. stageKept: the last touch was one, the mouse stays where it ended */
static struct Area stageArea;
static bool stageTouch, stageKept;
static int stylusX, stylusY; /* where the stylus is on the lower screen while it touches (PortHooks_map, PortHooks_stylus) */
static bool stylusDown;
/* PortHooks_key: the keys of the game's own lower screen, of its last picture */
enum { MAX_OWN_KEYS = 8 };
static uint32_t ownKeys[MAX_OWN_KEYS];
static int ownKeyCount;

static uint32_t keysDown[FLASH_MAX_KEYS]; /* key codes that are down (sent keyDown), 0-terminated */
#ifdef FLASH_AVM1_PLAYER
static bool movie_key(uint32_t code)
{
	for (int i = 0; i < FLASH_MAX_KEYS && keysDown[i]; i++) {
		if (keysDown[i] == code) {
			return true;
		}
	}
	return false;
}
#endif

static bool own_key(uint32_t code)
{
	for (int i = 0; i < ownKeyCount; i++)
		if (ownKeys[i] == code) {
			return true;
		}
	return false;
}

/* Flash_hostKeys / Flash_hostPointer (a host's own keyboard and mouse: the web build) */
static uint32_t hostKeys[FLASH_MAX_KEYS];
static int hostKeyCount;
static bool hostMouse, hostInside, hostDown;
static Number hostX, hostY;

void Flash_hostKeys(const uint32_t *codes, int count)
{
	hostKeyCount = 0;
	for (int i = 0; i < count && hostKeyCount < FLASH_MAX_KEYS; i++)
		if (codes[i] != 0 && codes[i] != FLASH_KEY_MOUSE) {
			hostKeys[hostKeyCount++] = codes[i];
		}
}

void Flash_hostPointer(bool inside, bool down, Number x, Number y)
{
	hostMouse = true;
	hostInside = inside, hostDown = down, hostX = x, hostY = y;
}

/* Flash_hostChar: the host's key presses since the last Flash_input; sent: its KEY_DOWN went out (key_set) */
#define MAX_HOST_CHARS 32
static struct {
	uint32_t keyCode, charCode;
	bool sent;
} hostChars[MAX_HOST_CHARS];
static int hostCharCount;

void Flash_hostChar(uint32_t keyCode, uint32_t charCode)
{
	if (keyCode == 0 || keyCode == FLASH_KEY_MOUSE || hostCharCount >= MAX_HOST_CHARS) {
		return;
	}
	hostChars[hostCharCount].keyCode = keyCode;
	hostChars[hostCharCount].charCode = charCode != 0 ? charCode : char_code(keyCode);
	hostChars[hostCharCount++].sent = false;
}

/* the charCode of a KEY_DOWN of this key: the host's first press of it not sent yet, else the key's own */
static uint32_t down_char(uint32_t code)
{
	for (int i = 0; i < hostCharCount; i++)
		if (hostChars[i].keyCode == code && !hostChars[i].sent) {
			hostChars[i].sent = true;
			return hostChars[i].charCode;
		}
	return char_code(code);
}

static bool host_key(uint32_t code)
{
	for (int i = 0; i < hostKeyCount; i++)
		if (hostKeys[i] == code) {
			return true;
		}
	return false;
}

/* this key is down now, or not: the events when that is new */
static void key_set(uint32_t code, bool now)
{
	int at = 0;
	while (at < FLASH_MAX_KEYS - 1 && keysDown[at] && keysDown[at] != code)
		at++;
	bool before = keysDown[at] == code;
	if (now && !before) {
		key_event("keyDown", code, down_char(code));
		keysDown[at] = code;
	} else if (!now && before) {
		key_event("keyUp", code, char_code(code));
		for (; at < FLASH_MAX_KEYS - 1 && keysDown[at]; at++)
			keysDown[at] = keysDown[at + 1];
	}
}

/* where the pointer is while nothing touches the screen (DisplayObject.pointerX starts there too) */
#define FLASH_POINTER_AWAY (-10000.0)

/* the picture of a Flixel cursor: a Bitmap (2.5: Mouse._cursor) or a FlxSprite (2.x: FlxMouse.cursor) */
static BitmapData *cursor_picture(Any cursor)
{
	static const char *const names[] = {"bitmapData", "_pixels", "pixels"};
	for (int i = 0; i < 3; i++) {
		Any v = member(cursor, names[i]);
		if (v.tag == ANY_T_RAW || v.tag == ANY_T_OBJ) {
			return v.u.p;
		}
	}
	return NULL;
}

/* No mouse arrow on a console (AGENTS.md rule 5). Flixel draws one at the mouse (FlxG.mouse.show). The game goes on
   believing that it is shown: FlxButton does nothing while FlxG.mouse.visible is false. So only its picture is made
   transparent: the standard arrow always, a picture of the game's own (a crosshair) while nothing touches the screen,
   or always with port.json "touch": {"cursor": false}. */
static void cursor_hide(bool touching)
{
	static Any seen; /* the cursor object that was looked at last */
	static bool standard, hidden;
	static Number alpha;
	Any mouse = PortHooks_mouse();
	if (mouse.tag != ANY_T_OBJ) {
		return;
	}
	Any cursor = member(mouse, "_cursor");
	if (cursor.tag != ANY_T_OBJ) {
		cursor = member(mouse, "cursor");
	}
	if (cursor.tag != ANY_T_OBJ || !dyn_has(cursor, any_str("alpha"))) {
		return;
	}
	if (seen.tag != ANY_T_OBJ || cursor.u.p != seen.u.p) {
		seen = cursor;
		hidden = false;
		alpha = num_member(cursor, "alpha", 1);
		standard = false;
		/* (an [Embed] of the class itself is a static, a decompiled one a variable that holds a class) */
		Any image = member(mouse, "ImgDefaultCursor");
		if (image.tag == ANY_T_UNDEF) {
			image = member(any_class(((const As3Object *)mouse.u.p)->klass), "ImgDefaultCursor");
		}
		const void *ref = image.tag == ANY_T_UNDEF || image.tag == ANY_T_NULL ? NULL : any_to_classref(image);
		BitmapData *own = cursor_picture(cursor), *arrow = ref != NULL ? cursor_picture(as3_new(ref, 0)) : NULL;
		if (own != NULL && arrow != NULL && own->width == arrow->width && own->height == arrow->height) {
			standard = true;
			for (int y = 0; standard && y < own->height; y++)
				for (int x = 0; standard && x < own->width; x++)
					standard = BitmapData_getPixel32(own, x, y) == BitmapData_getPixel32(arrow, x, y);
		}
	}
	bool hide = standard || Flash_game.noCursor || !touching;
	if (hide != hidden) {
		hidden = hide;
		dyn_set(cursor, "alpha", any_num(hide ? 0 : alpha));
	}
}

const char *Flash_hears(void)
{
	if (areaCount > 0 || Flash_bottomView() != NULL) {
		return "the lower screen";
	}
	const bool asked = hooksAsked;
	hooksAsked = false;
	if (asked) {
		return "the buttons";
	}
	if (Flash_game.network || Flash_game.capture) { /* what comes from outside is an answer to now as well */
		return "the network";
	}
	Any what = dyn_callv(stage, "nativeHearsInput", 0, NULL);
	if (what.tag == ANY_T_STR) {
		return what.u.s;
	}
#ifdef FLASH_AVM1_PLAYER
	return Avm1Movie_hears(movieVM, movieRoot);
#else
	return NULL;
#endif
}

void Flash_input(uint32_t buttons, bool touching, int touchX, int touchY)
{
	/* a touch of the game's own lower screen: one of its buttons, else the console button TOUCH (of the key lines only
	   then: while the lower screen shows the stage, the stylus is the mouse) */
	static bool ownTouch, touched; /* (a touch that began on another kind of lower screen is not one of this) */
	bool begins = touching && !touched;
	touched = touching;
	stylusDown = touching;
	stylusX = touchX, stylusY = touchY;
	if (!touching || !bottomOwn) {
		ownTouch = false, areaDown[0] = 0, stageTouch = false;
		if (!bottomOwn) {
			stageKept = false;
		}
	} else if (begins) {
		ownTouch = true, stageKept = false;
		for (int i = 0; i < areaCount; i++)
			if (touchX >= areas[i].x && touchX < areas[i].x + areas[i].w && touchY >= areas[i].y && touchY < areas[i].y + areas[i].h) {
				if (areas[i].stage) {
					stageArea = areas[i], stageTouch = stageKept = true;
				} else {
					strcpy(areaDown, areas[i].label);
				}
				break;
			}
	}
	for (int i = 0; stageTouch && i < areaCount; i++) { /* the part under a stylus that is held may show another place now (a lens) */
		if (areas[i].stage && areas[i].x == stageArea.x && areas[i].y == stageArea.y && areas[i].w == stageArea.w && areas[i].h == stageArea.h) {
			stageArea = areas[i];
		}
	}
	if (stageKept && !stageTouch) { /* the part it was on is gone (another screen of the game): no mouse there */
		stageKept = false;
		for (int i = 0; i < areaCount; i++)
			if (areas[i].stage && areas[i].x == stageArea.x && areas[i].y == stageArea.y && areas[i].w == stageArea.w && areas[i].h == stageArea.h) {
				stageKept = true;
			}
	}
	buttons &= ~(uint32_t)PORT_BTN_TOUCH;
	if (ownTouch && areaDown[0] == 0 && !stageTouch) {
		buttons |= PORT_BTN_TOUCH;
	}
	/* the key codes of the map, each once, with all the buttons that make it: made again only when the
	   map changed. Every frame searched the earlier lines for each line (155 lines a frame in Snailiad)
	   and every line for each code, pressed or not (audit 2026-11-26). */
	static FlashKey seen[FLASH_MAX_KEYS];
	static uint32_t codes[FLASH_MAX_KEYS], codeButtons[FLASH_MAX_KEYS];
	static int codeCount = -1;
	if (codeCount < 0 || memcmp(seen, Flash_keyMap, sizeof seen) != 0) {
		memcpy(seen, Flash_keyMap, sizeof seen);
		codeCount = 0;
		for (int i = 0; i < FLASH_MAX_KEYS && Flash_keyMap[i].button; i++) {
			uint32_t code = Flash_keyMap[i].keyCode;
			int c = 0;
			while (c < codeCount && codes[c] != code)
				c++;
			if (c == codeCount) {
				codes[codeCount] = code, codeButtons[codeCount++] = 0;
			}
			codeButtons[c] |= Flash_keyMap[i].button;
		}
	}
	for (int c = 0; c < codeCount; c++) {
		uint32_t code = codes[c];
		if (code == FLASH_KEY_MOUSE || code == 0) {
			continue; /* a button with no key (keyCode 0): a Controls screen may give it one later */
		}
		key_set(code, ((buttons & codeButtons[c]) != 0 && key_down(buttons, code, NULL)) || own_key(code) || host_key(code));
	}
	/* the keys of the game's own lower screen (PortHooks_key) and of the host's keyboard that no console button is */
	static uint32_t extra[MAX_OWN_KEYS + FLASH_MAX_KEYS];
	static int extraCount;
	for (int i = 0; i < extraCount; i++)
		if (!own_key(extra[i]) && !host_key(extra[i])) {
			key_set(extra[i], false);
		}
	extraCount = 0;
	for (int i = 0; i < ownKeyCount + hostKeyCount; i++) {
		uint32_t code = i < ownKeyCount ? ownKeys[i] : hostKeys[i - ownKeyCount];
		int c = 0;
		while (c < codeCount && codes[c] != code)
			c++;
		int e = 0;
		while (e < extraCount && extra[e] != code)
			e++;
		if (c == codeCount && e == extraCount) {
			extra[extraCount++] = code;
			key_set(code, true);
		}
	}
	/* the host's presses that were no new key: a repeat, or a second press in one frame (the key is down already) */
	for (int i = 0; i < hostCharCount; i++)
		if (!hostChars[i].sent) {
			int at = 0;
			while (at < FLASH_MAX_KEYS && keysDown[at] && keysDown[at] != hostChars[i].keyCode)
				at++;
			if (at < FLASH_MAX_KEYS && keysDown[at] == hostChars[i].keyCode) {
				key_event("keyDown", hostChars[i].keyCode, hostChars[i].charCode);
			}
		}
	hostCharCount = 0;
	/* the mouse button (a FLASH_KEY_MOUSE line): at the pointer, or on the Flixel button of its label */
	const char *label = NULL;
	bool mouseButton = key_down(buttons, FLASH_KEY_MOUSE, &label);
	if (areaDown[0] != 0) {
		mouseButton = true, label = areaDown;
	}
	lastButtons = buttons;
	if (bottomOwn) {
		touching = stageTouch; /* the game's own lower screen (port_hooks.h): the stylus is not on the stage, but in a part
		                          that stands for a part of it (PortHooks_touchStage) */
	}
	/* the lower screen shows the stage fitted to it: lower screen -> stage */
	Number s, ox, oy;
	Flash_fitBottom(&s, &ox, &oy);
	Number sx = (touchX - ox) / s, sy = (touchY - oy) / s;
	if (stageTouch) { /* (a stylus that leaves the part stays at its edge) */
		Number fx = (touchX + 0.5 - stageArea.x) / stageArea.w, fy = (touchY + 0.5 - stageArea.y) / stageArea.h;
		fx = fx < 0 ? 0 : fx > 0.9999 ? 0.9999 : fx;
		fy = fy < 0 ? 0 : fy > 0.9999 ? 0.9999 : fy;
		sx = stageArea.sx + fx * stageArea.sw, sy = stageArea.sy + fy * stageArea.sh;
		stageAtX = sx, stageAtY = sy;
	}
	if (bottomOwn && !stageKept && !hostMouse) {
		pointerSet = false;
	}
	if (!pointerSet && !touching) {
		pen.x = Flash_stageW / 2, pen.y = Flash_stageH / 2;
	}
	if (touching) {
		pointerSet = true;
	}
	bool began = pen.phase == PEN_UP && touching, wasPen = pen.phase != PEN_UP;
	bool over = false;
	bool portMouse = portPointerAt != 0 && portPointerAt == PortHooks_frame && !touching && pen.phase == PEN_UP;
	if (portMouse) {
		/* the port's mouse (PortHooks_pointer): a hover, or its button down, at a stage point. A stylus on the stage
		   comes first. ADAPTATION: a console has no mouse; a game's port/ makes one from the Circle Pad */
		touching = portPointerDown;
		over = !portPointerDown;
		pen.x = portPointerX, pen.y = portPointerY, pointerSet = true;
		sx = pen.x, sy = pen.y;
	} else if (hostMouse && !ownTouch) {
		/* the host's mouse, in stage pixels: over the stage with its button up is a hover (Pen_step's PEN_OVER), and the
		   pointer stays where it left the stage. (A console button that is the mouse button is not looked at.) While the
		   host touches the game's own lower screen (touching, touchX / touchY), that touch is read as the stylus's below. */
		touching = hostDown;
		over = hostInside && !hostDown;
		if (touching || over) {
			pen.x = hostX, pen.y = hostY, pointerSet = true;
		}
		sx = pen.x, sy = pen.y;
	} else {
		touching = Pen_step(&pen, touching, sx, sy, began && click_on_release());
		over = pen.phase == PEN_OVER;
		if (pen.phase != PEN_UP || wasPen) {
			sx = pen.x, sy = pen.y;
		} else if (mouseButton) {
			/* a button that is the mouse button: a click where the pointer is, or (from the frame it goes
			   down) on the Flixel button of its label; it comes up where it went down */
			Number bx = pen.x, by = pen.y;
			if (lastTouching) {
				bx = lastX, by = lastY;
			} else if (label != NULL && !button_point(label, &bx, &by)) {
				mouseButton = false; /* no such button now */
			}
			touching = mouseButton;
			sx = bx, sy = by;
		}
	}
	const As3Class *display = as3_class_named("DisplayObject");
#ifdef FLASH_AVM1_PLAYER
	static Number movedX = FLASH_POINTER_AWAY, movedY = FLASH_POINTER_AWAY;
	if ((touching || over) && (sx != movedX || sy != movedY)) {
		movedX = sx, movedY = sy;
		movieMouse |= 4;
	}
#endif
	if ((touching || over) && display != NULL) {
		dyn_set(any_class(display), "pointerX", any_num(sx));
		dyn_set(any_class(display), "pointerY", any_num(sy));
	}
	if (over) {
		Any t = mouse_target(sx, sy);
		mouse_over(t, sx, sy, false);
		mouse_event(t, "mouseMove", sx, sy, false);
	}
	if (touching && !lastTouching) {
		downTarget = mouse_target(sx, sy);
		mouse_over(downTarget, sx, sy, false);
		touch_event(downTarget, "touchBegin", sx, sy);
		mouse_event(downTarget, "mouseDown", sx, sy, true);
#ifdef FLASH_AVM1_PLAYER
		movieMouse |= 1;
#endif
	} else if (touching) {
		Any t = mouse_target(sx, sy);
		mouse_over(t, sx, sy, true);
		if (sx != lastX || sy != lastY) {
			touch_event(t, "touchMove", sx, sy);
		}
		mouse_event(t, "mouseMove", sx, sy, true);
	} else if (lastTouching) {
		/* the stylus has left the screen: where it was last */
		Any up = mouse_target(lastX, lastY);
		touch_event(up, "touchEnd", lastX, lastY);
		if (up.u.p == downTarget.u.p) {
			touch_event(up, "touchTap", lastX, lastY);
		}
		mouse_event(up, "mouseUp", lastX, lastY, false);
#ifdef FLASH_AVM1_PLAYER
		movieMouse |= 2;
		if (up.u.p == stage.u.p) {
			Avm1Movie_mouseOutside(movieVM);
		}
#endif
		if (up.u.p == downTarget.u.p) {
			mouse_event(up, "click", lastX, lastY, false);
		}
		downTarget = ANY_NULL;
	}
	if (!touching && !over && (lastTouching || bottomOwn) && display != NULL) {
		/* between touches the mouse stays where the stylus was, so what the game shows for the thing under it (a
		   tool tip, a price) can still be read; it went off the stage until 2026-12-03, only to hide the arrow
		   (cursor_hide does that now). No touch yet, or only a console button that is the mouse button: off it. */
		bool stay = pointerSet && (hostMouse || !bottomOwn || stageKept);
		dyn_set(any_class(display), "pointerX", any_num(stay ? pen.x : FLASH_POINTER_AWAY));
		dyn_set(any_class(display), "pointerY", any_num(stay ? pen.y : FLASH_POINTER_AWAY));
		if (!stay) {
			mouse_over(ANY_NULL, FLASH_POINTER_AWAY, FLASH_POINTER_AWAY, false);
		}
	}
	cursor_hide(touching || over);
	if (portWheelDelta != 0) {
		int d = portWheelDelta;
		portWheelDelta = 0;
		Number wx = pointerSet ? pen.x : Flash_stageW / 2.0;
		Number wy = pointerSet ? pen.y : Flash_stageH / 2.0;
		Any wt = mouse_target(wx, wy);
		if (wt.tag != ANY_T_OBJ) {
			wt = stage;
		}
		if (wt.tag == ANY_T_OBJ) {
			Any local = dyn_callv(wt, "globalToLocal", 1, (Any[]){any_point(Point_alloc(wx, wy))});
			Any lx = local.tag == ANY_T_OBJ || local.tag == ANY_T_POINT ? dyn_get(local, "x") : any_num(wx);
			Any ly = local.tag == ANY_T_OBJ || local.tag == ANY_T_POINT ? dyn_get(local, "y") : any_num(wy);
			Any ev = make("MouseEvent", 5, (Any[]){any_str("mouseWheel"), any_bool(true), any_bool(false), lx, ly});
			dyn_set(ev, "stageX", any_num(wx));
			dyn_set(ev, "stageY", any_num(wy));
			dyn_set(ev, "delta", any_num((Number)d));
			dyn_callv(wt, "dispatchEvent", 1, &ev);
		}
	}
	if (touching) {
		lastX = sx, lastY = sy;
	}
	lastTouching = touching;
}

static void render_into(BitmapData *target, Number s, Number ox, Number oy);

/* ---- the top-screen window (Flash_game.focus) ------------------------------------------------ */

static bool windowOn;
static Number windowX = -1, windowY = -1; /* top-left corner of the window in the stage */

/* the part of the stage the game wants on the top screen (PortHooks_view), w 0: all of it */
static Rectangle view;

void PortHooks_view(Number x, Number y, Number w, Number h)
{
	view = w > 0 && h > 0 ? Rectangle_new(x, y, w, h) : Rectangle_new(0, 0, 0, 0);
}

static bool view_on(void)
{
	return view.width > 0 && !Flash_game.tall;
}

/* what the top screen is for: the whole stage, or the part PortHooks_view names */
static Rectangle shown_part(void)
{
	return view_on() ? view : Rectangle_new(0, 0, Flash_stageW, Flash_stageH);
}
/* A part that reaches past the stage (a view as wide as the screen when the side panels went to the lower one): the stage
   picture is that part, else the whole stage. ADAPTATION: Flash shows nothing outside the stage of a page.
   So too when the whole stage would be more than 512 wide at the size that the part is shown at: its texture is then 1024
   wide, for each eye. Icarus Needs shows 560 of 800 pixels: 572x343, 1.4 MB, found no video memory, and the top screen
   stood still while the game went on (Azahar, 2026-12-22). The part itself is never larger than the screen */
static bool view_beyond(void)
{
	if (!view_on() || windowOn) {
		return false;
	}
	Number s, ox, oy;
	Flash_fit(&s, &ox, &oy);
	return view.x < 0 || view.y < 0 || view.x + view.width > Flash_stageW || view.y + view.height > Flash_stageH ||
		(Flash_stageW * s > 512 && view.width * s <= 512);
}
static Rectangle picture_part(void)
{
	return view_beyond() ? view : Rectangle_new(0, 0, Flash_stageW, Flash_stageH);
}
/* before a frame: the stage picture has the size of what it shows */
static void picture_size(void)
{
	Rectangle p = picture_part();
	int w = (int)ceil(p.width), h = (int)ceil(p.height);
	BitmapData_screenFit = fmin((Number)FLASH_SCREEN_W / p.width, (Number)FLASH_SCREEN_H / p.height); /* flash.h */
	if (stagePicture->width == w && stagePicture->height == h) {
		return;
	}
	stagePicture = BitmapData_new(w, h, false, 0xFF000000u | stageColor);
	const As3Class *display = as3_class_named("DisplayObject");
	dyn_set(any_class(display), "layerTarget", any_raw(stagePicture));
}
static int window_w(void) { Rectangle p = shown_part(); return p.width < FLASH_SCREEN_W ? (int)p.width : FLASH_SCREEN_W; }
static int window_h(void) { Rectangle p = shown_part(); return p.height < FLASH_SCREEN_H ? (int)p.height : FLASH_SCREEN_H; }

/* the point to keep in view, in stage pixels: the middle of FlxG.state.<object> (through the
   Flixel camera: x, scroll, zoom when the program has them), else the middle of the stage */
static void focus_point(Number *fx, Number *fy)
{
	*fx = Flash_stageW / 2.0, *fy = Flash_stageH / 2.0;
	const As3Class *klass = as3_class_named(Flash_game.focus.state);
	Any s = PortHooks_state();
	if (klass == NULL || s.tag != ANY_T_OBJ || !as3_is(s.u.p, klass)) {
		return;
	}
	Any o = member(s, Flash_game.focus.object);
	if (o.tag != ANY_T_OBJ) {
		return;
	}
	Number x = num_member(o, "x", 0) + num_member(o, "width", 0) / 2;
	Number y = num_member(o, "y", 0) + num_member(o, "height", 0) / 2 + Flash_game.focus.dy;
	Any cam = PortHooks_camera();
	if (cam.tag == ANY_T_OBJ) {
		Number zoom = num_member(cam, "zoom", 1);
		Any scroll = member(cam, "scroll");
		x = num_member(cam, "x", 0) + (x - num_member(scroll, "x", 0)) * zoom;
		y = num_member(cam, "y", 0) + (y - num_member(scroll, "y", 0)) * zoom;
	}
	*fx = x, *fy = y;
}

/* once a frame: the window glides towards the focus point (at most 4 pixels a frame) */
static void window_update(void)
{
	Rectangle part = shown_part();
	windowOn = Flash_game.focus.state != NULL && !Flash_game.tall && (part.width > FLASH_SCREEN_W || part.height > FLASH_SCREEN_H);
	if (!windowOn) {
		return;
	}
	int w = window_w(), h = window_h();
	Number fx, fy;
	focus_point(&fx, &fy);
	Number tx = fx - w / 2.0, ty = fy - h / 2.0;
	if (tx > part.x + part.width - w) { tx = part.x + part.width - w; }
	if (ty > part.y + part.height - h) { ty = part.y + part.height - h; }
	if (tx < part.x) { tx = part.x; }
	if (ty < part.y) { ty = part.y; }
	if (windowX < 0) { /* the first frame: there at once */
		windowX = tx;
		windowY = ty;
	}
	Number dx = tx - windowX, dy = ty - windowY;
	windowX += dx > 4 ? 4 : dx < -4 ? -4 : dx;
	windowY += dy > 4 ? 4 : dy < -4 ? -4 : dy;
	windowX = as3_floor(windowX + 0.5);
	windowY = as3_floor(windowY + 0.5);
}

void PortHooks_topFit(Number *scale, Number *x, Number *y)
{
	Flash_fit(scale, x, y);
}

/* PortHooks_drawOver: left out where the stage's part is drawn again for the lower screen (Gpu_upperOnly) */
static void draw_over(BitmapData *picture)
{
	bool was = Gpu_upperOnly;
	int32_t dx = Stereo_dx;
	Gpu_upperOnly = true, Stereo_dx = 0;
	PortHooks_drawOver(picture);
	Gpu_upperOnly = was, Stereo_dx = dx;
}

/* how many of the screen's pixels something of this size has. A last column that it covers by less than half is none: the GPU draws
   nothing where a pixel's middle is free, and the stage's colour was a thin line there (Lume: 800 pixels at 0.45 are 360.2, a white
   361st column, Azahar, 2026-12-22) */
static int shown_pixels(Number size)
{
	int n = (int)(size + 0.5);
	return n > 0 ? n : 1;
}

/* the GPU path: the stage into the stage picture, recorded (Gpu_screen); the views of the frame */
static void gpu_stage(void)
{
	Gpu_recording = true;
	Rectangle part = picture_part();
	bool beyond = view_beyond();
	BitmapData_fillRect(stagePicture, Rectangle_new(0, 0, stagePicture->width, stagePicture->height), 0xFF000000u | stageColor);
	stage3d_composite(); /* Stage3D content is behind the display list */
	{
		bool wasLower = Gpu_lowerOnly;
		if (stage2dLowerOnly) {
			Gpu_lowerOnly = true;
		}
		render_into(stagePicture, 1, -part.x, -part.y);
		Gpu_lowerOnly = wasLower;
	}
	draw_over(stagePicture);
	Gpu_recording = false;
	/* the scene is the stage at the size the top screen shows it (never larger than the stage): every
	   draw lands at its final size, and a large stage needs no large texture (480x540 -> 213x240) */
	Number s, ox, oy;
	Flash_fit(&s, &ox, &oy);
	if (s > 1) {
		s = 1;
	}
	/* the top-screen window: the scene is the whole stage 1:1, the GPU player shows the window of it */
	Port_windowed = windowOn || (view_on() && !beyond);
	Port_windowW = windowOn ? window_w() : 0;
	Port_windowH = windowOn ? window_h() : 0;
	Port_tall = Flash_game.tall;
	Port_windowX = windowOn ? (int)windowX : 0;
	Port_windowY = windowOn ? (int)windowY : 0;
	if (view_on() && !windowOn && !beyond) {
		Port_windowX = (int)(view.x * s + 0.5), Port_windowY = (int)(view.y * s + 0.5);
		Port_windowW = (int)(view.width * s + 0.5), Port_windowH = (int)(view.height * s + 0.5);
	}
	Port_viewCount = 1;
	Port_views[0] = (PortView){NULL, 0, 0, (float)s, (float)shown_pixels(part.width * s), (float)shown_pixels(part.height * s), {1, 1, 1, 1}};
	Port_sceneW = shown_pixels(part.width * s);
	Port_sceneH = shown_pixels(part.height * s);
	Port_sceneScale = (float)s;
	Port_sceneOffX = (float)part.x;
	Port_sceneOffY = (float)part.y;
	Number sb, bx, by;
	Flash_fitBottom(&sb, &bx, &by);
	Port_mirrorScale = (float)(sb / s), Port_mirrorX = (float)(bx + part.x * sb), Port_mirrorY = (float)(by + part.y * sb);
	if (Flash_gpuReference) { /* PC: the canvases (GPU surfaces) and the stage picture as the GPU draws them */
		Gpu_playSoftwareView(&Gpu_list, stagePicture, NULL, false, true);
	}
}

void Flash_active(bool on)
{
	Any arg = any_bool(on);
	dyn_callv(stage, "setActive", 1, &arg);
}

Number Flash_frameRate(void)
{
	Any r = dyn_get(stage, "frameRate");
	Number fps = r.tag == ANY_T_NUM ? r.u.n : 0;
	return fps >= 1 && fps <= 1000 ? fps : 30;
}

/* the game's own lower screen, after its frame (port_hooks.h). On the GPU path the hook draws into the
   lower screen's view: its rectangles are recorded fills and its texts copies of cached text pictures,
   played by the platform (Flash_bottomView). A CPU picture redrawn every frame cost Mode 5.5 ms of its
   frame on the 3DS (Azahar, 2026-11-27: 45 fps instead of 60). The PC plays the view into bottomPicture. */
static void bottom_frame(void)
{
	PortHooks_frame++;
	if (bottomClear && !bottomClearMade) { /* the stage under it from now on: transparent pictures */
		bottomClearMade = true;
		bottomPicture = bottomView = NULL;
	}
	if (bottomPicture == NULL) {
		bottomPicture = BitmapData_new(FLASH_BOTTOM_W, FLASH_BOTTOM_H, bottomClear, bottomClear ? 0 : 0xFF000000u);
	}
	if (Flash_gpu && bottomView == NULL) {
		bottomView = BitmapData_new(FLASH_BOTTOM_W, FLASH_BOTTOM_H, bottomClear, bottomClear ? 0 : 0xFF000000u);
		bottomView->gpuView = true;
	}
	Port_lowerStageW = Port_lowerStageH = 0; /* (PortHooks_bottomStage, every frame) */
	Port_lowerStageSkip3d = false;
	if (bottomClear && (!Flash_gpu || Flash_gpuReference)) { /* (the view needs nothing: what is recorded into it this frame is all it shows) */
		BitmapData_fillRect(bottomPicture, Rectangle_new(0, 0, FLASH_BOTTOM_W, FLASH_BOTTOM_H), 0);
	}
	uint64_t t0 = Flash_profClock ? Flash_profClock() : 0;
	int32_t dx = Stereo_dx;
	Stereo_dx = 0;
	if (Flash_gpu) {
		Gpu_recording = true;
		areaCount = ownKeyCount = 0;
		bottomOwn = PortHooks_drawBottom(bottomView);
		Gpu_recording = false;
		if (bottomOwn && Flash_gpuReference) { /* PC: the picture the console shows, for frame_N_bottom.png */
			Gpu_playSoftwareView(&Gpu_list, bottomPicture, bottomView, false, false);
		}
	} else {
		areaCount = ownKeyCount = 0;
		bottomOwn = PortHooks_drawBottom(bottomPicture);
	}
	Stereo_dx = dx;
	if (Flash_profClock) {
		Flash_bottomUs += Flash_profClock() - t0;
	}
}

static void render_into(BitmapData *target, Number s, Number ox, Number oy);

BitmapData *Flash_bottom(void)
{
	if (Flash_game.tall && !bottomOwn && bottomPicture != NULL) { /* (PC: the picture of the lower half) */
		Number s, ox, oy;
		Flash_fitBottom(&s, &ox, &oy);
		Matrix m = {s, 0, 0, s, ox, oy};
		BitmapData_fillRect(bottomPicture, Rectangle_new(0, 0, FLASH_BOTTOM_W, FLASH_BOTTOM_H), 0xFF000000u);
		BitmapData_draw(bottomPicture, Flash_stagePicture(), &m, NULL, NULL, NULL, false);
		return bottomPicture;
	}
	if (bottomOwn && Port_lowerStageW > 0 && bottomPicture != NULL) { /* (PC) the part of the stage, the own picture over it */
		if (bottomShot == NULL) {
			bottomShot = BitmapData_new(FLASH_BOTTOM_W, FLASH_BOTTOM_H, false, 0xFF000000u);
		}
		Number z = FLASH_BOTTOM_W / (Number)Port_lowerStageW;
		BitmapData_fillRect(bottomShot, Rectangle_new(0, 0, FLASH_BOTTOM_W, FLASH_BOTTOM_H), Port_lowerStageColor);
		/* the stage drawn again at that size, as the 3DS does (sharp), without the top screen's only draws */
		lowerPass = true;
		if (!Port_lowerStageSkip3d) {
			for (int i = 0; i < STAGE3D_MAX_LAYERS; i++) {
				if (stage3dLayers[i].buffer != NULL && stage3dLayers[i].visible) {
					Matrix m = {z, 0, 0, z, (stage3dLayers[i].x - Port_lowerStageX) * z, (stage3dLayers[i].y - Port_lowerStageY) * z};
					BitmapData_draw(bottomShot, stage3dLayers[i].buffer, &m, NULL, NULL, NULL, true);
				}
			}
		}
		render_into(bottomShot, z, -Port_lowerStageX * z, -Port_lowerStageY * z);
		lowerPass = false;
		BitmapData_draw(bottomShot, bottomPicture, NULL, NULL, NULL, NULL, false);
		return bottomShot;
	}
	return bottomOwn ? bottomPicture : NULL;
}

BitmapData *Flash_bottomView(void)
{
	return bottomOwn && Flash_gpu ? bottomView : NULL;
}

void PortHooks_rect(BitmapData *dst, int x, int y, int w, int h, uint32_t color)
{
	if ((color >> 24) == 0xFF) {
		BitmapData_fillRect(dst, Rectangle_new(x, y, w, h), color);
	} else if ((color >> 24) && Gpu_records(dst)) {
		Gpu_fillBlend(dst, Rectangle_new(x, y, w, h), color);
	} else if (color >> 24) {
		for (int yy = y < 0 ? 0 : y; yy < y + h && yy < dst->height; yy++)
			for (int xx = x < 0 ? 0 : x; xx < x + w && xx < dst->width; xx++)
				BitmapData_setPixel32(dst, xx, yy, BitmapData_blendOver(color, BitmapData_getPixel32(dst, xx, yy), dst->transparent));
	}
}

void PortHooks_bar(BitmapData *dst, int x, int y, int w, int h, Number value, Number max, uint32_t color)
{
	PortHooks_rect(dst, x, y, w, h, 0xFFFFFFFFu);
	PortHooks_rect(dst, x + 1, y + 1, w - 2, h - 2, 0xFF000000u);
	Number t = max > 0 ? value / max : 0;
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	int fill = (int)((w - 4) * t + 0.5);
	if (fill > 0) {
		PortHooks_rect(dst, x + 2, y + 2, fill, h - 4, color);
	}
}

bool PortHooks_stylus(int *x, int *y)
{
	hooksAsked = true;
	if (x != NULL) {
		*x = stylusX;
	}
	if (y != NULL) {
		*y = stylusY;
	}
	return stylusDown;
}

static bool stickDragging, stickReanchor;
static Number stickX, stickY;
static uint32_t stickLastFrame;

void PortHooks_dragStick(Number sx, Number sy, Number speed, Number minX, Number minY, Number maxX, Number maxY)
{
	if (PortHooks_frame <= 1u || PortHooks_frame < stickLastFrame) {
		stickDragging = false;
		stickReanchor = false;
	}
	stickLastFrame = PortHooks_frame;
	if (stylusDown) {
		if (stickDragging) {
			PortHooks_pointer(stickX, stickY, false);
			stickDragging = false;
		}
		stickReanchor = false;
		return;
	}
	Number mag2 = sx * sx + sy * sy;
	bool active = mag2 > 0.0225; /* deadzone radius 0.15 */
	Number cx = (minX + maxX) * 0.5;
	Number cy = (minY + maxY) * 0.5;
	if (!active) {
		if (stickDragging) {
			PortHooks_pointer(stickX, stickY, false);
			stickDragging = false;
		}
		stickReanchor = false;
		return;
	}
	if (stickReanchor || !stickDragging) {
		stickX = cx;
		stickY = cy;
		PortHooks_pointer(stickX, stickY, true);
		stickDragging = true;
		stickReanchor = false;
		return;
	}
	Number nx = stickX + sx * speed;
	Number ny = stickY - sy * speed;
	Number padX = (maxX - minX) * 0.08;
	Number padY = (maxY - minY) * 0.08;
	if (padX < 12.0) {
		padX = 12.0;
	}
	if (padY < 12.0) {
		padY = 12.0;
	}
	if (nx < minX + padX || nx > maxX - padX || ny < minY + padY || ny > maxY - padY) {
		PortHooks_pointer(stickX, stickY, false);
		stickDragging = false;
		stickReanchor = true;
		return;
	}
	stickX = nx;
	stickY = ny;
	PortHooks_pointer(stickX, stickY, true);
}

bool PortHooks_touchArea(int x, int y, int w, int h, const char *label)
{
	if (areaCount >= MAX_AREAS || label == NULL || strlen(label) >= sizeof areas[0].label) {
		return false;
	}
	AS3_SKIP_ROOT_ONCE(areas);
	areas[areaCount].x = x, areas[areaCount].y = y, areas[areaCount].w = w, areas[areaCount].h = h;
	strcpy(areas[areaCount].label, label);
	areas[areaCount].stage = false;
	areaCount++;
	return areaDown[0] != 0 && strcmp(areaDown, label) == 0;
}

bool PortHooks_touchStage(int x, int y, int w, int h, Number stageX, Number stageY, Number stageW, Number stageH)
{
	if (areaCount >= MAX_AREAS || w <= 0 || h <= 0) {
		return false;
	}
	AS3_SKIP_ROOT_ONCE(areas);
	areas[areaCount++] = (struct Area){x, y, w, h, "", true, stageX, stageY, stageW, stageH};
	return stageTouch && stageArea.x == x && stageArea.y == y && stageArea.w == w && stageArea.h == h;
}

void PortHooks_key(uint32_t keyCode)
{
	if (keyCode != 0 && keyCode != FLASH_KEY_MOUSE && ownKeyCount < MAX_OWN_KEYS && !own_key(keyCode)) {
		ownKeys[ownKeyCount++] = keyCode;
	}
}

void PortHooks_picture(BitmapData *dst, const BitmapData *picture, Number x, Number y, Number scale, Number alpha)
{
	if (picture == NULL || alpha <= 0 || scale <= 0) {
		return;
	}
	if (scale == 1 && alpha >= 1) {
		BitmapData_copyPixels(dst, picture, Rectangle_new(0, 0, picture->width, picture->height), Point_new(x, y), true);
		return;
	}
	Matrix m = {scale, 0, 0, scale, x, y};
	ColorTransform ct = ColorTransform_new(1, 1, 1, alpha, 0, 0, 0, 0);
	BitmapData_draw(dst, picture, &m, alpha < 1 ? &ct : NULL, NULL, NULL, scale != as3_floor(scale));
}

/* the game's pictures a lower screen asked for, each read once (Embed_bitmapData makes a new copy at every call:
   once a frame it was a new bitmap a frame). Kept in this table, a root of the collector; emptied when the game
   starts again in another language (restart_game), whose copy of a picture may differ (port/lang/pictures) */
#define MAX_KEPT_PICTURES 32
static struct {
	const char *name;
	BitmapData *picture;
} keptPictures[MAX_KEPT_PICTURES];

BitmapData *PortHooks_embedPicture(const char *embedName)
{
	int i = 0;
	for (; i < MAX_KEPT_PICTURES && keptPictures[i].name != NULL; i++) {
		if (strcmp(keptPictures[i].name, embedName) == 0) {
			return keptPictures[i].picture;
		}
	}
	BitmapData *picture = Embed_bitmapData(embedName);
	if (i < MAX_KEPT_PICTURES) {
		keptPictures[i].name = embedName;
		keptPictures[i].picture = picture;
	} else {
		char line[300];
		snprintf(line, sizeof line, "PortHooks_embedPicture: more than %d pictures, %s is read again each time",
			MAX_KEPT_PICTURES, embedName);
		Port_note(line);
	}
	return picture;
}

static void forget_kept_pictures(void)
{
	memset(keptPictures, 0, sizeof keptPictures);
}

void PortHooks_pictureFrame(BitmapData *dst, const BitmapData *strip, int frameW, int frameH, int frame, Number x, Number y,
	Number scale)
{
	if (strip == NULL || frameW <= 0 || frameH <= 0 || scale <= 0) {
		return;
	}
	int perRow = strip->width / frameW;
	if (perRow <= 0) {
		return;
	}
	int fx = frame % perRow, fy = frame / perRow;
	/* the whole strip, moved so that this frame is at x, y, and cut to it: no copy of the frame, so two frames of one
	   picture can be drawn in one picture (a copy changed for the second would show twice on the GPU's list) */
	Matrix m = {scale, 0, 0, scale, x - fx * frameW * scale, y - fy * frameH * scale};
	Rectangle clip = Rectangle_new(x, y, frameW * scale, frameH * scale);
	BitmapData_draw(dst, strip, &m, NULL, NULL, &clip, scale != as3_floor(scale));
}

void PortHooks_map(MapView *v, int x, int y, int w, int h, Number mapW, Number mapH, Number hereX, Number hereY, int *left, int *top)
{
	bool touching = PortHooks_touchArea(x, y, w, h, "#portmap");
	MapView_step(v, w, h, mapW, mapH, hereX, hereY, touching, stylusX, stylusY, left, top);
	*left += x, *top += y;
}

void PortHooks_pictureIn(BitmapData *dst, const BitmapData *picture, Number left, Number top, Number scale, int x, int y, int w, int h)
{
	if (picture != NULL && scale > 0) {
		Matrix m = {scale, 0, 0, scale, left, top};
		Rectangle window = Rectangle_new(x, y, w, h);
		BitmapData_draw(dst, picture, &m, NULL, NULL, &window, false);
	}
}

/* what the game draws for its lower screen while it draws its frame (port_hooks.h) */
static BitmapData *canvas;
static uint32_t canvasFrame;

BitmapData *PortHooks_canvas(int w, int h)
{
	if (canvas == NULL || canvas->width != w || canvas->height != h) {
		canvas = BitmapData_new(w, h, true, 0);
		canvas->gpuSurface = Flash_gpu;
		canvasFrame = 0;
	}
	if (canvasFrame != PortHooks_frame + 1) {
		canvasFrame = PortHooks_frame + 1;
		BitmapData_fillRect(canvas, Rectangle_new(0, 0, w, h), 0);
	}
	return canvas;
}

BitmapData *PortHooks_canvasPicture(void)
{
	return canvas != NULL && canvasFrame == PortHooks_frame ? canvas : NULL;
}

int PortHooks_textBox(BitmapData *dst, int x, int y, int w, const char *text, int size, uint32_t color, const char *align)
{
	const char *font = "system";
	int lineH = (int)TextRender_lineHeight(font, size), top = y;
	while (text != NULL && *text) {
		/* the words that fit into one line */
		char line[256];
		size_t n = 0, fits = 0;
		size_t firstCp = 1;
		while (firstCp < 4 && ((unsigned char)text[firstCp] & 0xC0) == 0x80) {
			firstCp++;
		}
		int wide = 0;
		while (text[n] && text[n] != '\n' && text[n] != '\r' && n < sizeof line - 1) {
			/* one code point (its UTF-8 bytes) at a time, never cut inside one */
			char one[5] = {text[n], 0, 0, 0, 0};
			size_t k = 1;
			while (k < 4 && ((unsigned char)text[n + k] & 0xC0) == 0x80) {
				one[k] = text[n + k];
				k++;
			}
			if (n + k > sizeof line - 1) {
				break;
			}
			wide += TextRender_advanceText(font, size, one);
			if (wide > w) {
				break;
			}
			n += k;
			if (text[n] == ' ' || text[n] == 0 || text[n] == '\n' || text[n] == '\r') {
				fits = n;
			}
		}
		if (fits == 0) {
			fits = n > 0 ? n : (text[0] != '\n' && text[0] != '\r' ? firstCp : 0); /* a word wider than the box is cut */
			if (fits == 0 && text[0] == 0) {
				break;
			}
		}
		memcpy(line, text, fits);
		line[fits] = 0;
		if (dst != NULL && fits > 0) {
			PortHooks_text(dst, x, y, w, line, size, color, align, NULL);
		}
		y += lineH;
		text += fits;
		while (*text == ' ') {
			text++;
		}
		if (*text == '\r' || *text == '\n') {
			text += text[0] == '\r' && text[1] == '\n' ? 2 : 1;
		}
	}
	return y - top;
}

/* Flixel's own button (org/flixel/data/button.png) at any size: up, under the pointer, pressed */
static void bevel(BitmapData *dst, int x, int y, int w, int h, int state)
{
	static const uint32_t COLORS[3][5] = { /* the rim's upper left and lower right; the face's light edge, the face, its dark edge */
		{0xFFA2A2A2u, 0xFF3B3B3Bu, 0xFFF2F2F2u, 0xFFC0C0C0u, 0xFF878787u},
		{0xFFA2A2A2u, 0xFF3B3B3Bu, 0xFFFBFBFBu, 0xFFD3D3D3u, 0xFFA5A5A5u},
		{0xFFA2A2A2u, 0xFF747474u, 0xFF747474u, 0xFFA1A1A1u, 0xFFA1A1A1u}};
	const uint32_t *c = COLORS[state];
	PortHooks_rect(dst, x, y, w, h, 0xFF000000u);
	PortHooks_rect(dst, x + 1, y + 1, w - 2, h - 2, 0xFF747474u);
	PortHooks_rect(dst, x + 1, y + 1, w - 2, 1, c[0]);
	PortHooks_rect(dst, x + 1, y + h - 2, w - 2, 1, c[1]);
	PortHooks_rect(dst, x + 2, y + 2, w - 4, h - 4, 0xFF000000u);
	PortHooks_rect(dst, x + 3, y + 3, w - 6, h - 6, c[3]);
	PortHooks_rect(dst, x + 3, y + 3, w - 6, 1, c[2]);
	PortHooks_rect(dst, x + 3, y + h - 4, w - 6, 1, c[4]);
}

bool PortHooks_button(BitmapData *dst, int x, int y, int w, int h, const char *label, const char *text, bool on)
{
	bool lit = PortHooks_touchArea(x, y, w, h, label);
	if (text == NULL) {
		text = label;
	}
	bevel(dst, x, y, w, h, lit || on ? 2 : 0);
	int wide = TextRender_advanceText("system", 16, text); /* by code point: "Türkçe" is UTF-8 */
	int size = wide + 8 > w || h < 24 ? 8 : 16;
	PortHooks_text(dst, x, y + (h - size - 4) / 2, w, text, size, on && !lit ? 0xFFFFFFFFu : 0xFF333333u, "center", NULL);
	return lit;
}

void PortHooks_start(BitmapData *dst, const char *title, const char *keys)
{
	PortHooks_rect(dst, 0, 0, 320, 240, 0xFF000000u);
	PortHooks_text(dst, 0, 20, 320, title, 16, 0xFFFFFFFFu, "center", NULL);
	bool lit = PortHooks_touchStage(0, 0, 320, 240, 0, 0, Flash_stageW, Flash_stageH);
	bevel(dst, 70, 58, 180, 56, lit ? 2 : 0);
	PortHooks_text(dst, 70, 76, 180, "START", 16, 0xFF333333u, "center", NULL);
	PortHooks_text(dst, 0, 134, 320, keys, 8, 0xFFFFFFFFu, "center", NULL);
}

/* the Flixel buttons in the group tree under o */
static void collect_buttons(Any o, Any *out, int *count, int max, int depth)
{
	if (o.tag != ANY_T_OBJ || depth > 8 || *count >= max) {
		return;
	}
	if (member(member(o, "label"), "text").tag == ANY_T_STR) {
		out[(*count)++] = o;
		return;
	}
	Any m = member(o, "members");
	if (m.tag == ANY_T_OBJ && as3_is_list_class(((const As3Object *)m.u.p)->klass)) {
		As3List *list = m.u.p;
		for (int32_t i = 0; i < (int32_t)list->length; i++)
			collect_buttons(LIST_AT(list, i), out, count, max, depth + 1);
	}
}

/* looked for now and then, not in every frame: a state can have hundreds of objects */
static Any buttonsFound[12], buttonsState;
static int buttonsCount;
static uint32_t buttonsAt;

static void forget_buttons_cache(void)
{
	memset(buttonsFound, 0, sizeof buttonsFound);
	buttonsState = ANY_NULL;
	buttonsCount = 0;
	buttonsAt = 0;
}

int PortHooks_buttons(BitmapData *dst, int x, int y, int w, int h)
{
	Any now = PortHooks_state();
	if (now.u.p != buttonsState.u.p || now.tag != buttonsState.tag || PortHooks_frame - buttonsAt >= 20) {
		buttonsState = now, buttonsAt = PortHooks_frame;
		buttonsCount = 0;
		memset(buttonsFound, 0, sizeof buttonsFound);
		collect_buttons(now, buttonsFound, &buttonsCount, 12, 0);
	}
	int n = 0;
	Any shown[12];
	for (int i = 0; i < buttonsCount; i++)
		if (any_to_bool(dyn_get(buttonsFound[i], "exists")) && any_to_bool(dyn_get(buttonsFound[i], "visible"))) {
			shown[n++] = buttonsFound[i];
		}
	if (n == 0) {
		return 0;
	}
	int cols = n <= 3 ? 1 : 2, rows = (n + cols - 1) / cols, gap = 6;
	int cw = (w - gap * (cols - 1)) / cols, ch = (h - gap * (rows - 1)) / rows;
	if (ch > 44) {
		ch = 44;
	}
	int top = y + (h - (rows * ch + (rows - 1) * gap)) / 2;
	for (int i = 0; i < n; i++) {
		int bx = x + (i % cols) * (cw + gap), by = top + (i / cols) * (ch + gap);
		const char *label = any_to_str(dyn_get(dyn_get(shown[i], "label"), "text"));
		PortHooks_button(dst, bx, by, cw, ch, label, NULL, false);
	}
	return n;
}

/* text pictures of PortHooks_text on a GPU view: the last TEXT_CACHE lines drawn (a lower screen shows the
   same words frame after frame; a number that changes makes a new one, the oldest is dropped) */
#define TEXT_CACHE 48
static struct {
	char text[96];
	char font[48];
	int size;
	uint32_t color, used;
	BitmapData *pic;
} textCache[TEXT_CACHE];

static void forget_text_cache(void)
{
	memset(textCache, 0, sizeof textCache);
}

static BitmapData *text_picture(const char *font, int size, const char *line, int width, int lineH, uint32_t color)
{
	static uint32_t clock;
	clock++;
	int oldest = 0;
	for (int i = 0; i < TEXT_CACHE; i++) {
		if (textCache[i].pic != NULL && textCache[i].size == size && textCache[i].color == color &&
			!strcmp(textCache[i].font, font) && !strcmp(textCache[i].text, line)) {
			textCache[i].used = clock;
			return textCache[i].pic;
		}
		if (textCache[i].used < textCache[oldest].used) {
			oldest = i;
		}
	}
	if (width <= 0 || lineH <= 0 || strlen(line) >= sizeof textCache[0].text || strlen(font) >= sizeof textCache[0].font) {
		return NULL;
	}
	BitmapData *pic = BitmapData_new(width + 2, lineH + 2, true, 0);
	bool was = Gpu_recording;
	Gpu_recording = false;
	TextRender_drawText(pic, font, size, line, 0, 0, color & 0xFFFFFFu, 1, 0, 0, 1, 0, 0, 1, 1, 1, (color >> 24) / 255.0, 0, 0, 0, 0);
	Gpu_recording = was;
	strcpy(textCache[oldest].text, line);
	strcpy(textCache[oldest].font, font);
	textCache[oldest].size = size;
	textCache[oldest].color = color;
	textCache[oldest].used = clock;
	textCache[oldest].pic = pic;
	return pic;
}

void PortHooks_text(BitmapData *dst, int x, int y, int w, const char *text, int size, uint32_t color, const char *align,
	const char *font)
{
	PortHooks_textScaled(dst, x, y, w, text, size, color, align, font, 1);
}

void PortHooks_textScaled(BitmapData *dst, Number x, Number y, Number w, const char *text, int size, uint32_t color, const char *align,
	const char *font, Number scale)
{
	if (text == NULL) {
		return;
	}
	if (font == NULL) {
		font = "system";
	}
	int lineH = (int)TextRender_lineHeight(font, size);
	while (*text) {
		const char *end = strchr(text, '\n');
		size_t n = end ? (size_t)(end - text) : strlen(text);
		char line[256];
		if (n >= sizeof line) {
			n = sizeof line - 1;
		}
		memcpy(line, text, n);
		line[n] = 0;
		/* by code point, not by byte: a letter of two UTF-8 bytes (İ, Ş, é) measured as two wrong ones moved a centred
		   line (Snailiad's Turkish menu, 2026-12-10) */
		int width = TextRender_advanceText(font, size, line);
		Number lx = x;
		if (align != NULL && !strcmp(align, "center")) {
			lx = scale == 1 ? x + (int)(w - width) / 2 : x + (int)((w / scale - width) / 2) * scale;
		} else if (align != NULL && !strcmp(align, "right")) {
			lx = x + w - width * scale;
		}
		if (Gpu_records(dst) || scale != 1) {
			/* a GPU view: the line's picture, drawn once and kept, copied in (one recorded command) */
			PortHooks_picture(dst, text_picture(font, size, line, width, lineH, color), lx, y, scale, 1);
		} else {
			TextRender_drawText(dst, font, size, line, lx, y, color & 0xFFFFFFu, 1, 0, 0, 1, 0, 0, 1, 1, 1, (color >> 24) / 255.0, 0, 0, 0, 0);
		}
		y += lineH * scale;
		if (end == NULL) {
			break;
		}
		text = end + 1;
	}
}

/* Flash_parts: the time since the last mark into part k */
static uint64_t partAt;
static void part_mark(int k)
{
	if (Flash_partsClock == NULL) {
		return;
	}
	uint64_t now = Flash_partsClock();
	if (k >= 0) {
		Flash_parts[k] += now - partAt;
	}
	partAt = now;
}

/* ADAPTATION: a language chosen on the lower screen starts the game again at once, in the same program, where
   Flash has no languages to choose. The game's texts, its data files and pictures in that language (as3_embed_path)
   are read again as at a start; the saves are files and stay. Between two frames, never inside one: what the old
   start's objects hold is let go with them (the collector takes them; no game code runs between) */
/* the saves that changed and that the game leaves to Flash's end (SharedObject.keep) */
static void keep_saves(void)
{
	const As3Class *saves = as3_class_named("SharedObject");
	if (saves != NULL) {
		dyn_callv(any_class(saves), "keep", 0, NULL);
	}
}

static void restart_game(void)
{
	restartWanted = false;
	keep_saves();
	const As3Class *mixer = as3_class_named("SoundMixer");
	if (mixer != NULL) {
		dyn_callv(any_class(mixer), "stopAll", 0, NULL); /* the old start's sounds: no object will stop them later */
	}
	languageNow = languageChosen;
	use_language();
	load_tables(false);
	Embed_forget();
	forget_kept_pictures();
	forget_text_cache();
	forget_buttons_cache();
	if (!as3_statics_restore()) {
		Port_note("language: the statics were not kept, the game goes on as it is");
		return;
	}
	stage = downTarget = overTarget = ANY_NULL;
	memset(stage3dLayers, 0, sizeof stage3dLayers);
	view = (Rectangle){0, 0, 0, 0};
	windowX = windowY = -1;
	if (!start_document()) {
		Port_note("language: the game could not be started again");
	}
	as3_gc_collect(); /* the old start's objects, at once: two of them at a time would not fit on the 3DS */
}

/* Is little memory free, or only small holes? Lume had 9.9 MB free of a 64 MB console's heap and no hole for a video's 337 KB:
   out of memory, with the pictures of scenes long left still there (2026-12-22) */
static bool memory_low(void)
{
	enum { LOW_KB = 8192, HOLE = 1 << 20 };
	if (as3_gc_free_kb == NULL) {
		return false;
	}
	if (as3_gc_free_kb() < LOW_KB) {
		return true;
	}
	void *hole = malloc(HOLE);
	free(hole);
	return hole == NULL;
}

/* as3.h as3_gc_last_hook: the SWF's pictures that this frame has not drawn */
static bool let_go_step(int step);
static bool let_go_of_pictures(int step)
{
	FT_START(ftReclaim, FT_RECLAIM, 0, 0, 0, step);
	const bool lent = Flash_lentHook != NULL && Flash_lentHook(step == 4); /* (that one writes pictures on the card) */
	const bool made = let_go_step(step) || lent;
	FT_STOP(ftReclaim, made ? FT_OK : FT_FAILED, 0);
	BITMAP_CHECK_ALL("the end of step", step);
	return made;
}
static bool let_go_step(int step)
{
	if (step == 1) {
		BitmapData_urgentSpareGive();
		uint32_t n = Embed_letGo();
		if (n > 0) {
			char line[96];
			snprintf(line, sizeof line, "no room for a block: %u pictures went back to their files", (unsigned)n);
			Port_note(line);
		}
		return n > 0;
	}
	if (step == 4) {
		enum { STORE_AT_ONCE = 4 << 20 };
		uint32_t n = BitmapData_storeUrgent(STORE_AT_ONCE);
		const uint32_t *left = BitmapData_storeLeft;
		char line[200];
		snprintf(line, sizeof line, "no room for a block: %u pictures the program made went to the card (not: %u in work, %u small or held, %u could not be written)",
			(unsigned)n, (unsigned)left[STORE_IN_WORK], (unsigned)left[STORE_SMALL], (unsigned)left[STORE_NO_FILE]);
		Port_note(line);
		return n > 0;
	}
	if (step == 3) {
		uint32_t n = BitmapData_packAgain();
		if (n > 0) {
			char line[96];
			snprintf(line, sizeof line, "no room for a block: %u unpacked pictures were packed again", (unsigned)n);
			Port_note(line);
		}
		return n > 0;
	}
	if (step == 2) {
		uint32_t n = BitmapData_packUrgent();
		const uint32_t *left = BitmapData_urgentLeft;
		if (n + left[0] + left[1] + left[2] > 0) {
			char line[200];
			snprintf(line, sizeof line, "no room for a block: %u pictures the program made were packed (not: %u in work, %u hardly smaller, %u no room for it)",
				(unsigned)n, (unsigned)left[URGENT_IN_WORK], (unsigned)left[URGENT_NO_SMALLER], (unsigned)left[URGENT_NO_ROOM]);
			Port_note(line);
		}
		return n > 0;
	}
	static const char *const holders[] = {"SwfCharacter", "DisplayObject"};
	bool some = false;
	for (int i = 0; i < 2; i++) {
		const As3Class *c = as3_class_named(holders[i]);
		if (c != NULL && any_to_bool(dyn_callv(any_class(c), "urgent", 0, NULL))) {
			some = true;
		}
	}
	if (!some) {
		return false;
	}
	Port_note("no room for a block: the pictures out of sight were given away");
	return true;
}

void Flash_frame(void)
{
	if (restartWanted) {
		restart_game();
	}
	part_mark(-1);
	BITMAP_CHECK_ALL("the start of a frame", 0);
	/* the timeline's pictures that nothing shows any more, when little memory is free (SwfCharacter.sweep) */
	enum { SWEEP_FRAMES = 16 };
	static uint32_t sweeps;
	enum { KEEP_FRAMES = 300 };
	if (sweeps % KEEP_FRAMES == KEEP_FRAMES - 1) {
		keep_saves();
	}
	if (++sweeps % SWEEP_FRAMES == 0) {
		OverTarget_keep(&overTarget, stage);
		const As3Class *swf = as3_class_named("SwfCharacter");
		if (swf != NULL) {
			/* Large scenes can consume the last few MiB before another sweep.
			   Start releasing the cold timeline pictures while marking can
			   still finish incrementally, without forcing a full collection. */
			bool pressure = as3_gc_free_kb != NULL && as3_gc_free_kb() < 12u * 1024u;
			Any args[2] = {any_bool(pressure || memory_low()), any_bool(pressure)};
			dyn_callv(any_class(swf), "sweep", 2, args);
		}
	}
	Stereo_dx = 0; /* a throw out of a draw skips its Stereo_leave */
	if (Flash_gpu) {
		picture_size();
		Gpu_beginFrame(stagePicture); /* a new, empty display list */
		/* the layer bitmaps of the last frame may be used again: here, before the game's own draws (a
		   vector shape drawn into a GPU-recorded camera buffer uses one too, DisplayObject.drawContent);
		   the stage drawn after it must not take the same ones */
		const As3Class *display = as3_class_named("DisplayObject");
		dyn_callv(any_class(display), "layersBegin", 0, NULL);
		dyn_set(any_class(display), "bakeOff", any_bool(PortHooks_layered && Stereo_maxShift > 0));
		/* the top screen shows the stage smaller: text layers smoothed (DisplayObject.layerSmooth, tests @text_smooth) */
		Number fitS, fitX, fitY;
		Flash_fit(&fitS, &fitX, &fitY);
		dyn_set(any_class(display), "layerSmooth", any_bool(fitS < 1));
		Gpu_shownScale = Gpu_maskLayers && !lens.made && fitS < 1 ? fitS : 1; /* (the lens shows a part of the stage larger) */
		Gpu_recording = true;
	}
	part_mark(FLASH_PART_BEGIN);
#ifdef FLASH_AVM1_PLAYER
	FT_START(ftAvm, FT_AVM1, 0, 0, 0, 0);
	/* ADAPTATION: a 60 Hz presentation can span more ticks than the original movie. */
	movieTime += avm1_movieRate;
	while (documentRate > 0 && movieTime >= documentRate) {
		movieTime -= documentRate;
		Avm1Movie_advance(movieVM, movieRoot);
		for (int i = 0; i < movieKeyCount; i++) {
			Avm1Movie_key(movieVM, movieRoot, movieKeys[i].code, movieKeys[i].chr, movieKeys[i].down);
		}
		movieKeyCount = 0;
		/* ADAPTATION: stylus contact provides the first hover position. */
		if (movieMouse & 4) {
			Avm1Movie_mouseMove(movieVM, movieRoot);
		}
		if (movieMouse & 1) {
			Avm1Movie_mouse(movieVM, movieRoot, true);
		}
		if (movieMouse & 2) {
			Avm1Movie_mouse(movieVM, movieRoot, false);
		}
		movieMouse = 0;
	}
	movie_sound_sweep();
	list_movie_buttons();
	FT_STOP(ftAvm, FT_OK, 0);
	part_mark(FLASH_PART_AVM1);
#endif
	FT_START(ftEnter, FT_ENTER, 0, 0, 0, 0);
	dyn_callv(stage, "enterFrame", 0, NULL);
	FT_STOP(ftEnter, FT_OK, 0);
	part_mark(FLASH_PART_ENTER);
	FT_START(ftWindow, FT_WINDOW, 0, 0, 0, 0);
	window_update();
	FT_STOP(ftWindow, FT_OK, 0);
	part_mark(FLASH_PART_WINDOW);
	if (Flash_gpu) {
		Gpu_recording = false;
		FT_START(ftStage, FT_STAGE, 0, 0, 0, 0);
		gpu_stage();
		FT_STOP(ftStage, FT_OK, 0);
	}
	part_mark(FLASH_PART_STAGE);
	FT_START(ftAfter, FT_AFTER, 0, 0, 0, 0);
	bottom_frame();
	/* between frames: SOUND_COMPLETE of the sounds that ended (flash.media.SoundChannel, when the program has it) */
	const As3Class *channel = as3_class_named("SoundChannel");
	if (channel != NULL) {
		dyn_callv(any_class(channel), "poll", 0, NULL);
	}
	if (Flash_gpu) {
		/* after the last of the frame's game code: the bottom hook and a SOUND_COMPLETE listener may still read a
		   surface alias by its original command index */
		Gpu_pruneCopies();
		Gpu_pruneFills();
	}
	FT_STOP(ftAfter, FT_OK, 0);
	part_mark(FLASH_PART_AFTER);
}

static void render_into(BitmapData *target, Number s, Number ox, Number oy)
{
	static As3DynSite renderSite;
	dyn_callv_site(&renderSite, AS3_SCOPE_ALL, stage, "renderRoot", 4,
		(Any[]){any_raw(target), any_num(s), any_num(ox), any_num(oy)});
}

/* StageScaleMode.SHOW_ALL: the whole stage, as large as fits a w x h screen, centred */
static void fit_part(int w, int h, Number partW, Number partH, Number *scale, Number *ox, Number *oy)
{
	Number s = (Number)w / partW;
	if ((Number)h / partH < s) {
		s = (Number)h / partH;
	}
	*scale = s;
	*ox = as3_floor((w - partW * s) / 2);
	*oy = as3_floor((h - partH * s) / 2);
}

static void fit(int w, int h, Number *scale, Number *ox, Number *oy)
{
	fit_part(w, h, Flash_stageW, Flash_stageH, scale, ox, oy);
}

/* PC: nothing of the stage outside the part the game wants (PortHooks_view) */
static void view_edges(BitmapData *dst)
{
	if (!view_on()) {
		return;
	}
	Number s, ox, oy;
	Flash_fit(&s, &ox, &oy);
	int x = (int)(ox + as3_floor(view.x * s + 0.5)), y = (int)(oy + as3_floor(view.y * s + 0.5));
	int w = (int)(view.width * s + 0.5), h = (int)(view.height * s + 0.5);
	BitmapData_fillRect(dst, Rectangle_new(0, 0, FLASH_SCREEN_W, y), 0xFF000000u);
	BitmapData_fillRect(dst, Rectangle_new(0, y + h, FLASH_SCREEN_W, FLASH_SCREEN_H - y - h), 0xFF000000u);
	BitmapData_fillRect(dst, Rectangle_new(0, 0, x, FLASH_SCREEN_H), 0xFF000000u);
	BitmapData_fillRect(dst, Rectangle_new(x + w, 0, FLASH_SCREEN_W - x - w, FLASH_SCREEN_H), 0xFF000000u);
}

void Flash_fit(Number *scale, Number *ox, Number *oy)
{
	if (Flash_game.tall) {
		*scale = 1;
		*ox = (FLASH_SCREEN_W - Flash_stageW) / 2;
		*oy = FLASH_SCREEN_H + FLASH_BOTTOM_H - Flash_stageH;
		return;
	}
	if (view_on() && !windowOn) { /* (never larger than the stage: sharp pixels) */
		fit_part(FLASH_SCREEN_W, FLASH_SCREEN_H, view.width, view.height, scale, ox, oy);
		if (*scale > 1) {
			*scale = 1;
			*ox = as3_floor((FLASH_SCREEN_W - view.width) / 2);
			*oy = as3_floor((FLASH_SCREEN_H - view.height) / 2);
		}
		*ox -= as3_floor(view.x * *scale + 0.5);
		*oy -= as3_floor(view.y * *scale + 0.5);
		return;
	}
	if (windowOn) {
		/* the top-screen window: 1:1, the window's corner at the middle of the screen */
		*scale = 1;
		*ox = (FLASH_SCREEN_W - window_w()) / 2 - windowX;
		*oy = (FLASH_SCREEN_H - window_h()) / 2 - windowY;
		return;
	}
	fit(FLASH_SCREEN_W, FLASH_SCREEN_H, scale, ox, oy);
}

void Flash_fitBottom(Number *scale, Number *ox, Number *oy)
{
	if (Flash_game.tall) { /* (a stage wider than this screen loses as much at both sides) */
		*scale = 1;
		*ox = (FLASH_BOTTOM_W - Flash_stageW) / 2;
		*oy = FLASH_BOTTOM_H - Flash_stageH;
		return;
	}
	fit(FLASH_BOTTOM_W, FLASH_BOTTOM_H, scale, ox, oy);
}

BitmapData *Flash_render(void)
{
	if (screen == NULL) {
		screen = BitmapData_new(FLASH_SCREEN_W, FLASH_SCREEN_H, false, 0xFF000000u);
	}
	Number s, ox, oy;
	Flash_fit(&s, &ox, &oy);
	if (Flash_gpu) {
		/* the stage picture (played by Flash_frame on the PC) scaled as the GPU shows it (smooth) */
		BitmapData_fillRect(screen, Rectangle_new(0, 0, FLASH_SCREEN_W, FLASH_SCREEN_H), 0xFF000000u);
		Rectangle part = picture_part();
		Matrix m = {s, 0, 0, s, ox + as3_floor(part.x * s + 0.5), oy + as3_floor(part.y * s + 0.5)};
		BitmapData_draw(screen, stagePicture, &m, NULL, NULL, NULL, s != as3_floor(s));
		view_edges(screen);
		return screen;
	}
	Number w = Flash_stageW * s, h = Flash_stageH * s;
	BitmapData_fillRect(screen, Rectangle_new(0, 0, FLASH_SCREEN_W, FLASH_SCREEN_H), 0xFF000000u);
	BitmapData_fillRect(screen, Rectangle_new(ox, oy, ceil(w), ceil(h)), 0xFF000000u | stageColor);
	render_into(screen, s, ox, oy);
	view_edges(screen);
	return screen;
}

BitmapData *Flash_renderBottom(void)
{
	BitmapData *own = Flash_bottom();
	if (own != NULL) {
		return own;
	}
	static BitmapData *bottomScreen;
	if (bottomScreen == NULL) {
		bottomScreen = BitmapData_new(FLASH_BOTTOM_W, FLASH_BOTTOM_H, false, 0xFF000000u);
	}
	Number s, ox, oy;
	Flash_fitBottom(&s, &ox, &oy);
	Number w = Flash_stageW * s, h = Flash_stageH * s;
	BitmapData_fillRect(bottomScreen, Rectangle_new(0, 0, FLASH_BOTTOM_W, FLASH_BOTTOM_H), 0xFF000000u);
	BitmapData_fillRect(bottomScreen, Rectangle_new(ox, oy, ceil(w), ceil(h)), 0xFF000000u | stageColor);
	render_into(bottomScreen, s, ox, oy);
	return bottomScreen;
}

BitmapData *Flash_renderRight(void)
{
	static BitmapData *right, *rightStage;
	if (!Flash_gpu) {
		return NULL;
	}
	if (right == NULL) {
		right = BitmapData_new(FLASH_SCREEN_W, FLASH_SCREEN_H, false, 0xFF000000u);
	}
	if (rightStage == NULL || rightStage->width != stagePicture->width || rightStage->height != stagePicture->height) {
		rightStage = BitmapData_new(stagePicture->width, stagePicture->height, false, 0xFF000000u);
	}
	BitmapData_fillRect(rightStage, Rectangle_new(0, 0, rightStage->width, rightStage->height), 0xFF000000u | stageColor);
	Gpu_playSoftware(&Gpu_list, rightStage, true);
	Number s, ox, oy;
	Flash_fit(&s, &ox, &oy);
	BitmapData_fillRect(right, Rectangle_new(0, 0, FLASH_SCREEN_W, FLASH_SCREEN_H), 0xFF000000u);
	Rectangle part = picture_part();
	Matrix m = {s, 0, 0, s, ox + as3_floor(part.x * s + 0.5), oy + as3_floor(part.y * s + 0.5)};
	BitmapData_draw(right, rightStage, &m, NULL, NULL, NULL, s != as3_floor(s));
	view_edges(right);
	return right;
}

BitmapData *Flash_stagePicture(void)
{
	if (Flash_gpu) {
		return stagePicture; /* drawn by Flash_frame */
	}
	if (stagePicture == NULL) {
		stagePicture = BitmapData_new(Flash_stageW, Flash_stageH, false, 0xFF000000u);
	}
	BitmapData_fillRect(stagePicture, Rectangle_new(0, 0, Flash_stageW, Flash_stageH), 0xFF000000u | stageColor);
	stage3d_composite(); /* Stage3D content is behind the display list */
	if (!stage2dLowerOnly) {
		render_into(stagePicture, 1, 0, 0);
	}
	draw_over(stagePicture);
	return stagePicture;
}

/* ---- Flash_command: tests that drive the game by AS3 names ---------------------------------------- */

uint32_t Flash_commandFrame;

/* the same in an AS2 movie: _root, _root.member.member... */
static bool path_in_movie(const char *path)
{
	return strncmp(path, "_root", 5) == 0 && (path[5] == 0 || path[5] == '.');
}

static bool movie_value(const char *path, Any *out, bool quiet)
{
	Any v = ANY_UNDEF;
#ifdef FLASH_AVM1_PLAYER
	v = movieRoot;
#endif
	bool there = v.tag == ANY_T_OBJ, first = true;
	char buf[200];
	snprintf(buf, sizeof buf, "%s", path);
	for (char *part = strchr(buf, '.'), *next; there && part != NULL; part = next) {
		part++;
		next = strchr(part, '.');
		if (next != NULL) {
			*next = 0;
		}
		there = (first && PortHooks_movieVar(part, &v)) || PortHooks_movieMember(v, part, &v);
		first = false;
		if (!there && !quiet) {
			fprintf(stderr, "script: %s: no %s in the movie\n", path, part);
		}
	}
	*out = v;
	return there;
}

/* the value of a path: Class.member.member..., document.member... from the document class's object, or _root.member... in
   an AS2 movie (false when a part is missing; quiet: say nothing) */
static bool path_value(const char *path, Any *out, bool quiet)
{
	if (path_in_movie(path)) {
		return movie_value(path, out, quiet);
	}
	char buf[200];
	snprintf(buf, sizeof buf, "%s", path);
	char *part = buf, *dot = strchr(part, '.');
	if (dot != NULL) {
		*dot = 0;
	}
	const As3Class *k = as3_class_named(part);
	bool document = k == NULL && strcmp(part, "document") == 0;
	if (k == NULL && !document) {
		if (!quiet) {
			fprintf(stderr, "script: no class %s (%s)\n", part, path);
		}
		return false;
	}
	Any v = document ? documentObject : any_class(k);
	while (dot != NULL) {
		part = dot + 1;
		dot = strchr(part, '.');
		if (dot != NULL) {
			*dot = 0;
		}
		if (v.tag != ANY_T_OBJ && v.tag != ANY_T_CLASS) {
			if (!quiet) {
				fprintf(stderr, "script: %s: null before .%s\n", path, part);
			}
			return false;
		}
		if (part[0] >= '0' && part[0] <= '9') {
			/* an index: FlxG.state.members.3.x (an Array, a Vector, an object with numeric keys) */
			if (dyn_has(v, any_str("length")) && atof(part) >= any_to_num(dyn_get(v, "length"))) {
				if (!quiet) { /* (a Vector would throw a RangeError here, outside of any script) */
					fprintf(stderr, "script: %s: no element %s\n", path, part);
				}
				return false;
			}
			v = dyn_index(v, any_num(atof(part)));
			continue;
		}
		if (!dyn_has(v, any_str(part))) {
			if (!quiet) {
				fprintf(stderr, "script: %s: no member %s\n", path, part);
			}
			return false;
		}
		v = dyn_get(v, part);
	}
	*out = v;
	return true;
}

bool Flash_value(const char *path, Any *out)
{
	return path_value(path, out, true);
}

/* the object a path's last member belongs to, and that member's name */
static bool path_owner(const char *path, Any *owner, const char **member, bool quiet)
{
	static char head[200];
	const char *dot = strrchr(path, '.');
	if (dot == NULL || (size_t)(dot - path) >= sizeof head) {
		return false;
	}
	memcpy(head, path, (size_t)(dot - path));
	head[dot - path] = 0;
	*member = dot + 1;
	return path_value(head, owner, quiet) && (owner->tag == ANY_T_OBJ || owner->tag == ANY_T_CLASS);
}

/* one value of a command; *rest moves past it */
static Any command_value(const char **rest)
{
	const char *s = *rest;
	while (*s == ' ')
		s++;
	char tok[200];
	size_t n = 0;
	if (*s == '"') {
		s++;
		while (*s && *s != '"' && n < sizeof tok - 1)
			tok[n++] = *s++;
		if (*s == '"') {
			s++;
		}
		tok[n] = 0;
		*rest = s;
		return any_str(as3_strdup(tok));
	}
	while (*s && *s != ' ' && n < sizeof tok - 1)
		tok[n++] = *s++;
	tok[n] = 0;
	*rest = s;
	if (strcmp(tok, "true") == 0 || strcmp(tok, "false") == 0) {
		return any_bool(tok[0] == 't');
	}
	if (strcmp(tok, "null") == 0) {
		return ANY_NULL;
	}
	if (strncmp(tok, "new:", 4) == 0) {
		return make(tok + 4, 0, NULL);
	}
	if (tok[0] == '@') {
		Any v = ANY_UNDEF;
		path_value(tok + 1, &v, false);
		return v;
	}
	char *end;
	double d = strtod(tok, &end);
	if (end != tok && *end == 0) {
		return any_num(d);
	}
	return any_str(as3_strdup(tok));
}

static const char *next_word(const char **rest, char *word, size_t size)
{
	const char *s = *rest;
	while (*s == ' ')
		s++;
	size_t n = 0;
	while (*s && *s != ' ' && n < size - 1)
		word[n++] = *s++;
	word[n] = 0;
	*rest = s;
	return word;
}

/* `why`: the object at its path is not the one asked about */
static const void *whyKeep;
static bool why_pick(const void *object)
{
	return object != whyKeep;
}

void Flash_command(const char *command)
{
	char verb[16], path[200];
	const char *rest = command;
	next_word(&rest, verb, sizeof verb);
	bool quiet = verb[0] && verb[strlen(verb) - 1] == '?';
	if (quiet) {
		verb[strlen(verb) - 1] = 0;
	}
	if (strcmp(verb, "log") == 0) {
		/* {path} -> the value there */
		char out[400];
		size_t n = 0;
		for (const char *s = rest; *s == ' '; s++)
			rest = s + 1;
		for (const char *s = rest; *s && n < sizeof out - 1;) {
			const char *close = *s == '{' ? strchr(s, '}') : NULL;
			if (close == NULL) {
				out[n++] = *s++;
				continue;
			}
			char p[200];
			snprintf(p, sizeof p, "%.*s", (int)(close - s - 1), s + 1);
			Any v = ANY_UNDEF;
			const char *text = path_value(p, &v, true) ? (v.tag == ANY_T_OBJ ? any_className(v) : any_String(v)) : "none";
			n += (size_t)snprintf(out + n, sizeof out - n, "%s", text ? text : "none");
			if (n >= sizeof out) {
				n = sizeof out - 1;
			}
			s = close + 1;
		}
		out[n] = 0;
		fprintf(stderr, "SCRIPT %u %s\n", (unsigned)Flash_commandFrame, out);
		fflush(stderr);
		return;
	}
	if (strcmp(verb, "why") == 0) {
		/* why <Class> [path]: what keeps the objects of a class alive, on stderr (stderr.txt on the 3DS): their count and
		   the kinds of blocks that point to them, then the chain from a root to one that is not the object at path
		   (diagnosis: `why PlayState FlxG.state` - an old state kept after a new one began; Kingdom after a game over,
		   2026-12-10) */
		char cls[64];
		next_word(&rest, cls, sizeof cls);
		next_word(&rest, path, sizeof path);
		const As3Class *k = as3_class_named(cls);
		if (k == NULL) {
			fprintf(stderr, "SCRIPT %u why: no class %s\n", (unsigned)Flash_commandFrame, cls);
			return;
		}
		Any keep = ANY_UNDEF;
		whyKeep = path[0] && path_value(path, &keep, true) && keep.tag == ANY_T_OBJ ? keep.u.p : NULL;
		as3_gc_collect(); /* the live ones only */
		fprintf(stderr, "SCRIPT %u why %s:\n", (unsigned)Flash_commandFrame, cls);
		as3_gc_referrers(k, stderr);
		as3_gc_rootPathPick = why_pick;
		as3_gc_root_path(k, stderr);
		as3_gc_rootPathPick = NULL;
		whyKeep = NULL;
		fflush(stderr);
		return;
	}
	next_word(&rest, path, sizeof path);
	if (strcmp(verb, "ifis") == 0 || strcmp(verb, "ifnot") == 0) {
		char cls[64];
		next_word(&rest, cls, sizeof cls);
		Any v = ANY_UNDEF;
		const As3Class *k = as3_class_named(cls);
		bool is = path_value(path, &v, true) && v.tag == ANY_T_OBJ && k != NULL && as3_is(v.u.p, k);
		if (is == (verb[2] == 'i')) {
			Flash_command(rest);
		}
		return;
	}
	Any owner;
	const char *member;
	if (!path_owner(path, &owner, &member, quiet)) {
		if (!quiet) {
			fprintf(stderr, "script: %s %s: not found\n", verb, path);
		}
		return;
	}
	if (strcmp(verb, "set") == 0) {
		Any to = command_value(&rest);
		if (path_in_movie(path)) {
			PortHooks_movieSetMember(owner, member, to);
		} else {
			dyn_set(owner, member, to);
		}
	} else if (strcmp(verb, "call") == 0) {
		Any args[8];
		int argc = 0;
		while (argc < 8) {
			while (*rest == ' ')
				rest++;
			if (*rest == 0) {
				break;
			}
			args[argc++] = command_value(&rest);
		}
		if (!path_in_movie(path)) {
			dyn_callv(owner, member, argc, args);
		} else if (!PortHooks_movieCallOn(owner, member, argc, args, NULL)) {
			fprintf(stderr, "script: call %s: not a function\n", path);
		}
	} else {
		fprintf(stderr, "script: unknown command %s\n", verb);
	}
}

static void dump(Any o, int depth)
{
	if (o.tag != ANY_T_OBJ) {
		return;
	}
	const As3Class *k = ((As3Object *)o.u.p)->klass;
	fprintf(stderr, "%*s%s x=%g y=%g sx=%g visible=%d\n", depth * 2, "", k ? k->name : "?", any_to_num(dyn_get(o, "x")),
		any_to_num(dyn_get(o, "y")), any_to_num(dyn_get(o, "scaleX")), any_to_bool(dyn_get(o, "visible")));
	if (k != NULL && strcmp(k->name, "Bitmap") == 0) {
		Any b = dyn_get(o, "bitmapData");
		const BitmapData *bd = (b.tag == ANY_T_RAW || b.tag == ANY_T_OBJ) ? (const BitmapData *)b.u.p : NULL;
		if (bd == NULL) {
			fprintf(stderr, "%*s  bitmapData tag %d\n", depth * 2, "", (int)b.tag);
		}
		if (bd != NULL) {
			BITMAP_PIXELS(bd);
			uint32_t lit = 0;
			for (int32_t i = 0; i < bd->width * bd->height; i++)
				if ((bd->pixels[i] & 0xFFFFFFu) != 0) {
					lit++;
				}
			fprintf(stderr, "%*s  bitmapData %ldx%ld, %lu non-black pixels\n", depth * 2, "", (long)bd->width, (long)bd->height, (unsigned long)lit);
		}
	}
	if (!dyn_has(o, any_str("numChildren"))) {
		return;
	}
	int n = (int)any_to_num(dyn_get(o, "numChildren"));
	for (int i = 0; i < n; i++)
		dump(dyn_callv(o, "getChildAt", 1, (Any[]){any_num(i)}), depth + 1);
}

void Flash_dumpTree(void)
{
	dump(stage, 0);
}

void Flash_avm1Prof(bool on)
{
	avm1ProfWanted = on;
#ifdef FLASH_AVM1_PLAYER
	if (movieVM != NULL) {
		Avm1_profEnable(movieVM, on);
	}
#endif
}

void Flash_avm1ProfReport(void *file)
{
#ifdef FLASH_AVM1_PLAYER
	if (movieVM != NULL) {
		Avm1_profReport(movieVM, file);
	}
#else
	(void)file;
#endif
}
