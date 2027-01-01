/* The platform layer of a game translated WITH ITS OWN Flixel (tools/as2c). The game is a Flash
 * program: a Stage (tools/as2c/lib/flash/display/Stage.as)
 * with the document class on it; this file plays the Flash Player's part:
 *
 *   Flash_init      As3_gameTablesInit, the Stage (SWF size, colour, frame rate), the document class
 *                   made while the stage adopts it (DisplayObject.adoptingStage)
 *   Flash_input     console buttons -> KeyboardEvent KEY_DOWN / KEY_UP on the stage (key codes from
 *                   Flash_keyMap); the stylus -> MouseEvent MOUSE_DOWN / MOVE / UP and mouseX / mouseY
 *   Flash_frame     Stage.enterFrame (ENTER_FRAME to every listener, timers, EXIT_FRAME)
 *   Flash_render    the display list onto the screen picture: the stage scaled to fit
 *                   (StageScaleMode.SHOW_ALL into the console's top screen, 400 x 240)
 *
 * The AS3 side is reached by name through the reflection table (dyn_callv / as3_newv), so this file
 * knows no class of the game.
 */
#ifndef FLASH_PORT_H
#define FLASH_PORT_H
/* "game/game.h" through the include path: <game>/translated/game/game.h (written by tools/port.py) */
#include "game/game.h"
#include "../common/buttons.h"
#include "../common/gpuview.h"

#define FLASH_SCREEN_W 400
#define FLASH_SCREEN_H 240
/* the lower screen (320 x 240) shows the stage again, as large as fits (Flash_fitBottom): the stylus
   points at what it shows (MouseEvent). */
#define FLASH_BOTTOM_W 320
#define FLASH_BOTTOM_H 240
/* a FlashKey keyCode that is not a key: the button is the mouse button, at the pointer (where the
   stylus was last, at first the middle of the stage). */
#define FLASH_KEY_MOUSE 0x10000u

/* one console button -> one Flash key code (flash.ui.Keyboard); 0 = not used.
   state: NULL, or the line only counts while FlxG.state is of this class (a Flixel game; any version).
   label: with FLASH_KEY_MOUSE, the mouse is at the middle of the Flixel button with this label text
   while the button is down, else at the pointer. */
typedef struct FlashKey {
	uint32_t button;
	uint32_t keyCode;
	const char *state;
	const char *label;
} FlashKey;

/* The program as the Flash Player would start it: written by tools/port.py into
   <game>/translated/game/flash_game.c from the [SWF(width, height, backgroundColor, frameRate)]
   metadata and port.json ("title", "translated": {"document", "keys"}). */
typedef struct FlashGame {
	const char *title;
	const char *document; /* the document class (or its [Frame(factoryClass)] preloader) */
	int width, height;
	uint32_t color;
	Number frameRate;
	const FlashKey *keys; /* NULL = Flash_keyMap's default; else {0, 0}-terminated */
	/* the top-screen window: a stage larger than 400 x 240 is shown
	   1:1 (sharp pixels: 0.8 scaling drops rows and columns of 16-pixel tiles and pixel fonts) through
	   a 400 x 240 window that glides to keep FlxG.state.<object> in view while FlxG.state is a
	   <state>; dy moves the point down. state NULL: the whole stage, scaled (StageScaleMode.SHOW_ALL). */
	struct { const char *state, *object; int dy; } focus;
	/* port.json "touch": the classes of FlxG.state in which a touch is a click when it ENDS (platform/common/pen.h),
	   NULL-terminated, "*" = everywhere; NULL = none */
	const char *const *clickOnRelease;
	bool noCursor; /* the game's own mouse picture is not shown either (the standard arrow never is) */
	/* port.json "screens": "tall": a portrait stage, at most 400 x 480, 1:1 over both screens: its last 240 rows are the lower
	   screen, what is above them the upper one */
	bool tall;
	/* port/lang: the languages of the game's texts, code and name ("en", "English", "fr", "Fran\303\247ais", ...,
	   NULL), "en" first; NULL = the game has no tables (tools/as2c/lang.py, as3rt.h NativeText_lang) */
	const char *const *languages;
	/* port.json "translated": {"url"}: the address the game was published at (loaderInfo.url, LocalConnection.domain, AS2
	   _url): a game that runs on its own site only asks for it; NULL = a local file */
	const char *url;
	/* port.json "clock": "frames": getTimer goes on by one frame's time a frame, also when the frames are late. ADAPTATION: a
	   game that waits for a time while a clip plays its frames (Infectonator's doors: 500 ms for 20 frames at 40 a second)
	   breaks when one frame is late; so it runs slower instead */
	bool frameClock;
	/* port.json "network", "capture": the game may open sockets (flash/net_socket.c); it may use the console's cameras and
	   microphone (flash/capture.c). Without them it is told that there are none */
	bool network, capture;
	/* port.json "film": true: made to be watched; what the player can press in it (play, a scene, pause) does the same whenever it
	   is pressed. Its frames are made ahead of the screen beside its buttons too (platform/3ds/framelead.h) */
	bool film;
} FlashGame;
extern const FlashGame Flash_game;
/* the default: D-pad -> arrow keys, A -> X, B -> C, X -> Z, Y -> SPACE, L -> SHIFT, R -> CONTROL,
   SELECT -> ESCAPE, START -> ENTER (a game's port.json "keys" replaces it) */
#define FLASH_MAX_KEYS 48
extern FlashKey Flash_keyMap[FLASH_MAX_KEYS];

/* the SWF's [SWF(width, height, backgroundColor, frameRate)] and its document class */
bool Flash_init(const char *documentClass, int stageWidth, int stageHeight, uint32_t color, Number frameRate);
/* touchX / touchY: lower-screen pixels (see Flash_fitBottom). A key code may come from several
   buttons: it is down while any of them is. */
void Flash_input(uint32_t buttons, bool touching, int touchX, int touchY);
/* A host with a keyboard and a mouse of its own (the web build), before Flash_input. Flash_hostKeys: the Flash key
   codes (flash.ui.Keyboard) that are down now; each is down while it is in the list, besides the keys of the console
   buttons. Flash_hostPointer: the mouse, in stage pixels, instead of the stylus: inside = over the stage, down = its
   button; once called, Flash_input takes the mouse from it, and touching / touchX / touchY count only on the game's own
   lower screen (Flash_bottom), which such a host may show beside the stage. A console calls neither. */
void Flash_hostKeys(const uint32_t *codes, int count);
void Flash_hostPointer(bool inside, bool down, Number x, Number y);
/* the Circle Pad's position for this frame (-1..1, x right, y up), before Flash_input: a game's port/ reads it
   (port_hooks.h PortHooks_circle). Hosts without one never call it (0, 0) */
void Flash_circle(float x, float y);
/* Flash_hostChar: a press of a key of the host's keyboard, or its repeat while it is held, with the character it types
   (Shift and the keyboard's layout applied; 0: the key's own, as for a console button), in the order they came, before
   Flash_input. The key's KEY_DOWN carries that charCode (an input TextField types it), and a press of a key that is down
   already is one more KEY_DOWN, as the Flash Player sends while a key is held. A console calls it never. */
void Flash_hostChar(uint32_t keyCode, uint32_t charCode);
/* The console's wording of the game's English (port/lang/en.json, and its copies of the game's files and pictures in
   lang/en/; docs/PORTING_GUIDE.md 7.4): "Press A" where the game says "Press X", "the stylus" where it says "the mouse".
   true (the default): used, as on the 3DS. A host with the keyboard and the mouse the game was written for (the web build)
   sets it false before Flash_init: the game's own English texts and pictures are shown. Another language is its table's,
   and a text that table does not name is the game's own. A table's "keyboard" texts (port/lang/<code>.json: the wording
   for a keyboard and a mouse, also of the port's own texts, PORT_TEXT) come first there, and only there. */
extern bool Flash_consoleWording;
/* the stage's place on the top screen (StageScaleMode.SHOW_ALL): scale and top-left corner */
void Flash_fit(Number *scale, Number *ox, Number *oy);
/* the stage's place on the lower screen (320 x 240), the same way */
void Flash_fitBottom(Number *scale, Number *ox, Number *oy);
#include "port_hooks.h" /* PortHooks_state/camera/mouse/stageWidth/score: the game's defaults are generated */
/* the game's state as a number, the same on the PC and the 3DS: the random numbers taken so far and the class of
   the state. A replay compares it once a second (platform/common/script.h `check`) */
uint32_t Flash_stateHash(void);
/* could the player do something now that the program would notice: what it is ("button", "mouseMove", "Key.isDown"). NULL: whatever the
   player does, the program goes on in the same way, so its frames may be made ahead of the screen (platform/3ds/framelead.h). A look at
   the whole display list: not in every frame */
const char *Flash_hears(void);
/* memory has run out: what the platform has borrowed of it for frames that wait goes back first. all: also what is in use, once those
   frames have been shown (NULL: it has borrowed none) */
extern bool (*Flash_lentHook)(bool all);
/* PC: the AS1/2 movie's root clip (undefined: the game is no such movie). platform/host/movieplay.c */
Any Flash_movieRoot(void);
bool Flash_value(const char *path, Any *out); /* Class.member.member... or document.member...; false: a part is missing */
void Flash_frame(void);
/* the console's HOME menu or sleep (false) and the return (true): Event.DEACTIVATE / ACTIVATE */
void Flash_active(bool on);
/* the saves that changed and that the game leaves to Flash's end (SharedObject.keep) are written. It runs AS3 code: only
   between two frames. Flash_frame calls it now and then; the platform calls it when the program ends or may be ended */
void Flash_keepSaves(void);
/* stage.frameRate now: a program may change it while it runs (Flixel: FlxG.flashFramerate = 60), and
   the Flash Player then plays that many frames a second */
Number Flash_frameRate(void);
/* The GPU path (set before Flash_init). Every frame is recorded (flash/gpu.h): the game's draws into
   its canvases (Gpu_autoSurfaces) and the stage drawn into the stage picture (Gpu_screen, the stage's
   size, scale 1). After Flash_frame, Gpu_list holds the frame and Port_views / Port_scene* / Port_mirror*
   say where it goes; the platform plays it (platform/3ds/gpu.c) and the GPU scales it to the screens.
   Flash_gpuReference (PC): the list is played on the CPU right away, so Flash_render and
   Flash_stagePicture show what the GPU draws. */
extern bool Flash_gpu, Flash_gpuReference;
/* Port_note goes here when set (3DS: runtime.log) */
extern void (*Flash_noteHook)(const char *line);
/* A command on AS3 names, for tests that drive a game from inside (a script's `do` lines,
   platform/common/script.h). A path starts with a class name and goes on through members:
   FlxG.state.player.health_bar.
     set <path> <value>            assign (a static or an object member)
     call <path> [values...]       call a method
     ifis <path> <Class> <command> the command only when the object at path is a <Class>
     ifnot <path> <Class> <command>
     log <text>                    a line "SCRIPT <frame> <text>" on stderr; {path} is replaced by
                                   the value there (an object: its class name)
   Values: numbers, true / false / null, "text", new:<Class> (a new object), @<path> (the value
   there). `set?` / `call?`: nothing is said when a part of the path is missing. */
void Flash_command(const char *command);
extern uint32_t Flash_commandFrame; /* the frame number written by `log` (the platform sets it) */

/* the game's own lower-screen picture of the last frame (port_hooks.h PortHooks_drawBottom), NULL while the
   lower screen shows the stage (the default). Flash_bottomView: the GPU view it was recorded into (the
   GPU path; pass it to the player), else NULL. */
BitmapData *Flash_bottom(void);
/* microseconds spent in PortHooks_drawBottom (Flash_profClock), summed; the platform logs and clears it */
extern uint64_t Flash_bottomUs;
/* where Flash_frame's time goes, microseconds summed over the frames (Flash_partsClock set: every frame, four clock
   reads): the frame's start (a new display list, the layers), the game's enterFrame (its update and its own draws),
   the window, the stage picture (the display tree drawn or recorded), the lower screen and the sounds. The platform
   logs and clears them (runtime.log "game parts") */
enum { FLASH_PART_BEGIN, FLASH_PART_AVM1, FLASH_PART_ENTER, FLASH_PART_WINDOW, FLASH_PART_STAGE, FLASH_PART_AFTER, FLASH_PARTS };
extern uint64_t (*Flash_partsClock)(void);
extern uint64_t Flash_parts[FLASH_PARTS];
BitmapData *Flash_bottomView(void);
/* the screen picture (FLASH_SCREEN_W x FLASH_SCREEN_H), drawn again */
BitmapData *Flash_render(void);
/* the CPU lower-screen picture: the game's own bottom screen, or the stage fitted to 320 x 240 */
BitmapData *Flash_renderBottom(void);
/* PC (the GPU reference): the right eye's screen picture of the last frame (every draw shifted by its
   Stereo_dx), NULL without the GPU path */
BitmapData *Flash_renderRight(void);
/* the stage picture at the SWF's own size (what the Flash Player would show) */
BitmapData *Flash_stagePicture(void);
extern int Flash_stageW, Flash_stageH;
/* the display list on stderr (class, x, y, scaleX, visible), for finding why a picture is empty */
void Flash_dumpTree(void);
void Flash_avm1Prof(bool on);
void Flash_avm1ProfReport(void *file);

#endif
