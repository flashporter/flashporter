/* The per-game hooks of a translated game (docs/PORTING_GUIDE.md section 7.1).
 *
 * tools/port.py writes their default versions into translated/game/gen/PortHooks.c, so every game has
 * them and nothing changes for a game that does not replace them. A game replaces one in its own
 * port/common/PortHooks.c, port/3ds/PortHooks.c or port/pc/PortHooks.c (the override system,
 * tools/port_override.py), with the game's own types at hand (the file includes game.h).
 *
 *   PortHooks_drawBottom   the lower screen (320 x 240), drawn after every game frame into dst (an opaque
 *                          CPU bitmap, its last picture still in it). false = the default: the stage
 *                          again, as large as fits, and the stylus points at it (Flash_fitBottom).
 *                          While a game draws its own lower screen, the stylus is not a mouse.
 *
 * The helpers below draw into such a picture; text uses the Flash layer's fonts ("system" is Flixel's
 * nokiafc22; the sizes tools/port.py makes: 8, 10, 12, 16, 20, 24, 32, ...).
 */
#ifndef PORT_HOOKS_H
#define PORT_HOOKS_H
#include "game/game.h"
#include "../common/mapview.h"
#include "../common/relief.h"

bool PortHooks_drawBottom(BitmapData *dst);

/*   PortHooks_drawOver     what lies over the stage on the top screen only (a text to read large while the hand works below): called
 *                          after the stage was drawn, stage is the stage's picture in the SWF's own pixels. PortHooks_topFit says
 *                          how large they are shown: a picture drawn 1 / scale times as large has its own pixels on the screen
 *                          (PortHooks_picture, PortHooks_textScaled). The lower screen's part of the stage does not have it. */
void PortHooks_drawOver(BitmapData *stage);
/* the stage on the top screen: its pixels are scale times as large, its corner is at x, y of the 400 x 240 */
void PortHooks_topFit(Number *scale, Number *x, Number *y);
/*   PortHooks_layer        asked for every wrapped draw (a sprite, text, button, tile map: port.json "layers") before
 *                          it is drawn: false = not drawn (the lower screen shows it already); else *depth, 0 when it
 *                          is asked: -1 = out of the screen .. 0 = on it .. +1 = far away (the 3D slider; flash.h
 *                          Stereo_enter). A thing drawn over another is never behind it: the eyes would not agree.
 *                          Only a game whose port/ defines it is asked (port.json "layers" names the
 *                          generated draw functions to wrap: tools/port_layers.py).
 */
bool PortHooks_layer(void *object, float *depth);
/*                          It may also begin a picture in relief for this draw (platform/common/relief.h Relief_picture):
 *                          the wrapper ends it after the draw. */
/* a wrapped draw has given a depth (set by the wrappers): while the 3D picture is on, a timeline clip's still children are not
   made into one picture (SwfClip, DisplayObject.bakeOff), which would have one depth for all of them */
extern bool PortHooks_layered;
/* PortHooks_layer may set this for the draw it was asked about (the wrapper clears it first): drawn on the top screen only,
   left out of the stage's part on the lower screen (PortHooks_bottomStage). For what belongs above only: a game's own message
   boxes, its buttons when the lower screen has its own. The wrapper's functions: */
extern bool PortHooks_upperOnly;
bool PortHooks_upperBegin(void);    /* true: leave this draw out (the PC's lower picture is being drawn); else begins it */
void PortHooks_upperEnd(bool was);  /* (was: what PortHooks_upperWas gave) */
bool PortHooks_upperWas(void);

/* The game's current screen object (a menu, a play state): the lower screen, the focus window, the
   touch lines and the run log use it. Its default comes from the game's own configuration -
   port.json "hooks": {"state": {"class": "FlxG", "member": "state", "game": "_game"}} - which
   tools/port.py writes into generated/game/gen/PortHooks.c; a game's port/ code can replace it.
   NULL: none (a preloader). The platform never names a framework class itself. */
Any PortHooks_state(void);
/* PortHooks_state() when it is of klass, else NULL */
void *PortHooks_stateOf(const As3Class *klass);
/* The framework's camera object (the focus window, a button's place): the game's configuration
   port.json "hooks": {"camera": {"class": "FlxG", "member": "camera"}}; NULL: none */
Any PortHooks_camera(void);
/* the mouse object (the cursor picture) */
Any PortHooks_mouse(void);
/* the stage width in the game's own pixels (a button's place on the stage): 0 = unknown */
Number PortHooks_stageWidth(void);
/* the score written in trace.csv */
Number PortHooks_score(void);
/* the game's state when it is a T, else NULL */
#define PORT_STATE(T) ((T *)PortHooks_stateOf(&T##_class))

/* a filled rectangle (colour 0xAARRGGBB; an alpha below 0xFF is blended) */
void PortHooks_rect(BitmapData *dst, int x, int y, int w, int h, uint32_t color);
/* text in the box x .. x + w, lines split at '\n'; align "left", "center" or "right"; font NULL = "system" */
void PortHooks_text(BitmapData *dst, int x, int y, int w, const char *text, int size, uint32_t color, const char *align,
	const char *font);
/* the same text, each of its pixels scale times as large (its lines too); x, y, w are dst's own pixels */
void PortHooks_textScaled(BitmapData *dst, Number x, Number y, Number w, const char *text, int size, uint32_t color, const char *align,
	const char *font, Number scale);
/* a framed bar, full at value = max */
void PortHooks_bar(BitmapData *dst, int x, int y, int w, int h, Number value, Number max, uint32_t color);
/* Touch buttons on a game's own lower screen. A touch there is the mouse button on the Flixel button with this label
   text, as a FLASH_KEY_MOUSE key line with a label (flash_port.h); a touch anywhere else is the console button TOUCH of
   the key lines. Call it in PortHooks_drawBottom for each area, every time; true while it is touched. */
bool PortHooks_touchArea(int x, int y, int w, int h, const char *label);
/* true while the lower screen is touched; writes the stylus coordinates in 320x240 lower-screen pixels into *x and *y */
bool PortHooks_stylus(int *x, int *y);
/* This part of the lower screen stands for a part of the stage (in the SWF's own pixels): the stylus there is the mouse at
   that place. For buttons with pictures of their own, drawn here instead of above, and for a map to tap or to draw on. Call it
   every time as PortHooks_touchArea; the first area that has the touch takes it. True while it is touched. */
bool PortHooks_touchStage(int x, int y, int w, int h, Number stageX, Number stageY, Number stageW, Number stageH);
/* this key (flash.ui.Keyboard code) is down until the next picture: if (PortHooks_touchArea(..., "jump")) PortHooks_key(38); */
void PortHooks_key(uint32_t keyCode);
/* dispatches a MouseEvent.MOUSE_WHEEL event with this delta on the next frame (negative = zoom out, positive = zoom in) */
void PortHooks_wheel(int delta);
/* when true, the stage's 2D display list is hidden on the top screen (Stage3D stays visible) while still available to
   PortHooks_bottomStage2d on the lower screen (clean dual-screen 3D HUD/UI separation) */
void PortHooks_stage2dLowerOnly(bool on);
/* The top screen shows this part of the stage (in the SWF's own pixels), as large as fits but never enlarged, instead of the
   whole of it: for what is left when a panel went to the lower screen. It stays until it is changed; w = 0: the whole. The part
   may reach past the stage (a picture as wide as the screen): what the game has there is then seen. */
void PortHooks_view(Number x, Number y, Number w, Number h);
/* The lower screen shows this part of the stage (in the SWF's own pixels; w:h of 4:3 fills it), drawn from the game's frame
   again (sharp at any size: on the console its commands are played once more), under what PortHooks_drawBottom draws. Call
   it in PortHooks_drawBottom every time it is wanted: from the first call on, dst is transparent and starts empty each frame,
   and the stage shows where nothing was drawn. For the stylus on it: PortHooks_touchStage with the same part. */
void PortHooks_bottomStage(Number x, Number y, Number w, Number h);
/* like PortHooks_bottomStage, but shows only the 2D display list (no Stage3D replay) over a dark slate background */
void PortHooks_bottomStage2d(Number x, Number y, Number w, Number h);
/* THE STAGE UNDER A LENS, a whole lower screen for a game that is played with the stylus on a large picture: the stage, and every part of it
   up to `most` times as large. The left hand has all of it beside the stylus, and so has the right one:
     Circle Pad, C-stick     moves over the stage (also while something is dragged with the stylus)
     D-pad up / down, X / B  larger / smaller, towards the place touched last
     L or R                  there and back: the whole stage, or the part that was large last
     Y                       the whole stage
   A small map shows for a moment which part it is. Call it in PortHooks_drawBottom, which then returns true; what is drawn after it lies
   over the stage. active = false: the buttons are the game's in this frame, the picture stays. The top screen always shows the whole. */
void PortHooks_lens(BitmapData *dst, Number most, bool active);
/* the part of the stage it shows now (for what the port/ draws over it) */
void PortHooks_lensPart(Number *x, Number *y, Number *w, Number *h);
/* 3D of a Stage3D game that draws flat pictures (Starling): the right eye's picture is the whole Stage3D picture bent by this shape
   (flash.h Stereo_field, in stage pixels; copied, its grid stays the caller's), so the game's scene is drawn once and not for each eye.
   It stays until it is changed. NULL: none, a 3D scene is drawn for each eye */
void PortHooks_stage3dShape(const StereoField *shape);
const StereoField *Port_stage3dShape(void); /* (the platform's) */
/* Two effects on a Stage3D game's finished picture that it does not have itself, on the console only (the PC and Flash show the game as
   it is): corners lose light (ambient occlusion), and what is brighter than `threshold` shines on what is around it (bloom). Each
   0 (none) to 1; it stays until it is changed. For a game whose picture gains by it: it costs GPU time in every frame and for each eye */
void PortHooks_stage3dLook(Number corners, Number glow, Number threshold);
Stage3DLook Port_stage3dLook(void); /* (the platform's) */
/* The mouse, moved by the game's port/ (a pad that aims): in the NEXT frame it is at this stage point, a hover (down = false)
   or with its button down (mouseDown when it goes down, mouseUp and click when it comes up). Call it every frame it is
   wanted (from PortHooks_drawBottom); a frame without a call gives the mouse back to the stylus. A stylus on the stage
   comes first. */
void PortHooks_pointer(Number x, Number y, bool down);
/* Continuous analog mouse-drag driven by a stick (sx, sy in -1..1, y up): starts a drag at the centre of
   [minX..maxX, minY..maxY], advances by (sx, -sy) * speed each frame, and seamlessly releases and re-anchors
   at the centre near the bounds so 360-degree camera orbit never hits an edge. Yields automatically to stylus touch. */
void PortHooks_dragStick(Number sx, Number sy, Number speed, Number minX, Number minY, Number maxX, Number maxY);
/* the Circle Pad's position in this frame: x to the right, y up, each -1..1 (a recorded play keeps it: script.h stick).
   Its four directions are buttons too (CPAD_*, port.json keys); this is for a game that wants how far it is pushed */
void PortHooks_circle(Number *x, Number *y);
/* this console button (buttons.h PORT_BTN_*) is held in this frame, whatever key it is for the game */
bool PortHooks_held(uint32_t button);
/* the document class's object (the SWF's main timeline, a game without a framework): NULL before it is made */
Any PortHooks_document(void);
/* An AVM1 movie (tools/avm1: an AS1/AS2 SWF played by the movie's own actions): a variable of its root clip
   (_root.<name>), a member of such a value (an array's index or an object's field, by name) and a call of a
   method of the root clip (_root.<name>(args)). The value is a loan from the movie: read it now, do not keep
   it across frames (the memory collector moves things). false: no such variable/member/function, or not an
   AVM1 movie. Set: PortHooks_movieSet writes _root.<name>. */
bool PortHooks_movieVar(const char *name, Any *out);
void PortHooks_movieSet(const char *name, Any value);
bool PortHooks_movieMember(Any object, const char *name, Any *out);
bool PortHooks_movieCall(const char *name, int argc, const Any *args, Any *out);
/* The clip nearest to the root that has a variable, a function or a child of this name itself: for a movie that keeps its game in a
   clip without a name (Lume's saveGame). It looks through every clip: ask once in a while, not many times a frame. A loan too.
   movieSetMember writes <object>.<name>; movieCallOn calls <object>.<name>(args), also a clip's own method (gotoAndPlay):
   false when the call failed, or not an AVM1 movie. */
bool PortHooks_movieOwner(const char *name, Any *out);
void PortHooks_movieSetMember(Any object, const char *name, Any value);
bool PortHooks_movieCallOn(Any object, const char *name, int argc, const Any *args, Any *out);
/* 3D: the clip _root.<name>, with all in it, at this depth (DisplayObject.stereoDepth: -1 nearest .. 1 farthest). It stays until
   the clip is gone: call it every frame. false: no such clip now */
bool PortHooks_movieDepth(const char *name, Number depth);
/* a whole picture with its top-left corner at x, y (a sprite's framePixels, a text's) */
void PortHooks_picture(BitmapData *dst, const BitmapData *picture, Number x, Number y, Number scale, Number alpha);
/* One of the game's pictures for a lower screen, by its [Embed] name ("/assets/gfx/coin.png", as the generated C names it),
   read once and kept (up to 32; read again after a language change). Use this, not Embed_bitmapData, in PortHooks_drawBottom:
   that one makes a new copy at every call. The name is kept, not copied: a literal or the generated constant. */
BitmapData *PortHooks_embedPicture(const char *embedName);
/* Frame `frame` of a picture of frames frameW x frameH (side by side, then row after row, as Flixel's loadGraphic), its corner
   at x, y, scale times as large. Two frames of one picture may be drawn in one frame. */
void PortHooks_pictureFrame(BitmapData *dst, const BitmapData *strip, int frameW, int frameH, int frame, Number x, Number y,
	Number scale);
/* The game's own sprites on the lower screen, as the game draws them (colours, transparency, animation): a transparent picture
   of this size (the camera's), empty at the beginning of each frame. While a sprite is drawn that belongs to the lower screen,
   the port/ file puts it in the place of the camera's buffer. PortHooks_drawBottom then shows it, at any place and size:
   PortHooks_picture(dst, PortHooks_canvasPicture(), x, y, scale, 1). One size for the whole game; _canvasPicture: NULL when
   nothing was drawn into it in this frame. */
BitmapData *PortHooks_canvas(int w, int h);
BitmapData *PortHooks_canvasPicture(void);
/* text in lines of at most w pixels, split between words; returns its height (dst NULL: only that) */
int PortHooks_textBox(BitmapData *dst, int x, int y, int w, const char *text, int size, uint32_t color, const char *align);
/* one big touch button (PortHooks_touchArea) with this text (NULL = the label); on: drawn as the chosen one. The label of a
   Flixel button: a touch is a click on it. Another label: the game does what it wants while this is true. */
bool PortHooks_button(BitmapData *dst, int x, int y, int w, int h, const char *label, const char *text, bool on);
/* the whole lower screen for a title screen that waits for a click: a touch anywhere is one */
void PortHooks_start(BitmapData *dst, const char *title, const char *keys);
/* every Flixel button of the state as a big touch button in this part of the screen; returns how many */
int PortHooks_buttons(BitmapData *dst, int x, int y, int w, int h);
/* A map in a window of the lower screen, larger than it (mapview.h): it follows hereX, hereY (in units of the map, mapW x mapH of
   them), the stylus pulls it, MapView_zoom(v, zooms, count, +1 or -1) makes it larger or smaller. *left, *top: where the corner of
   the map is on the screen, v->zoom: the pixels for one unit. The buttons in front of it (+ and -) are asked for before it. */
void PortHooks_map(MapView *v, int x, int y, int w, int h, Number mapW, Number mapH, Number hereX, Number hereY, int *left, int *top);
/* a picture with its corner at left, top, only what is in the window x, y, w, h */
void PortHooks_pictureIn(BitmapData *dst, const BitmapData *picture, Number left, Number top, Number scale, int x, int y, int w, int h);
/* THE LANGUAGE (port/lang, as3rt.h NativeText_lang): the game's languages from 0 ("en", the console's wording of its own
   texts), as port.py lists them in Flash_game.languages; 0 of them: the game has no tables. The choice is saved in the
   game's data folder, and the game starts again in it before the next frame, in the same program (flash_port.c
   restart_game: its statics as before its first line, its texts, data files and pictures read again; saves stay). */
int PortHooks_languageCount(void);
const char *PortHooks_languageCode(int i);
const char *PortHooks_languageName(int i); /* in that language: "Fran\303\247ais" */
int PortHooks_language(void);       /* the one the game runs in */
int PortHooks_languageChosen(void); /* the one chosen (the game runs in it from the next frame) */
bool PortHooks_chooseLanguage(int i); /* false: not saved */
void PortHooks_startLanguage(void);   /* flash_port.c Flash_init: the saved choice, its tables */
/* one row for any number of languages: "<", a language's name, ">". The arrows step through the names, round, and
   nothing else; a touch on a name other than the running language's chooses it (PortHooks_chooseLanguage: the game
   starts again once, in it). Under it a line: "touch the language" in the language shown, or that the choice could
   not be saved. Returns the height it took (0: fewer than two languages, nothing drawn). */
int PortHooks_languagePicker(BitmapData *dst, int x, int y, int w, int h);
/* a text of the port's own lower screen in the chosen language: PORT_TEXT("menu", "MENU") is the id "port.menu" of
   port/lang (port.py lang-scan lists them from the C files of port/common); the id and the text are string literals */
#define PORT_TEXT(id, text) NativeText_lang("port." id, text)
/* the same with an id made at run time (a line of a list: "port.weapon1"); id must stay (a literal, or static) */
#define PORT_TEXT_ID(id, text) NativeText_lang(id, text)
/* THE PLAYER'S OWN SETTINGS, for a game whose port/ has a page for them: whole numbers by name, kept in the game's data folder
   (names of letters and digits, up to 31 of them, 16 settings). saveSetting: false = it could not be written; it counts all the same */
int PortHooks_setting(const char *name, int otherwise);
bool PortHooks_saveSetting(const char *name, int value);
/* how loud the music (sounds of half a minute and longer) and all other sounds are, 0..1, over what the game itself sets */
void PortHooks_volumes(Number music, Number effects);
/* the 3D slider counts this much more (1: as it is, 2: the whole depth at its middle). Its lowest place stays off */
void PortHooks_stereoStrength(Number times);
extern float Port_stereoStrength; /* (the platform's) */
/* frames shown so far (blinking) */
extern uint32_t PortHooks_frame;

#endif
