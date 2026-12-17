/* The console buttons: the same bits on the 3DS, in test scripts (script.c) and in platform/flash. */
#ifndef FLASHPORTER_BUTTONS_H
#define FLASHPORTER_BUTTONS_H
#include <stdint.h>
/* ---- console buttons (the same bits on the 3DS and in host test scripts) ---- */
enum {
	PORT_BTN_A = 1 << 0,
	PORT_BTN_B = 1 << 1,
	PORT_BTN_X = 1 << 2,
	PORT_BTN_Y = 1 << 3,
	PORT_BTN_L = 1 << 4,
	PORT_BTN_R = 1 << 5,
	PORT_BTN_ZL = 1 << 6, /* New 3DS only */
	PORT_BTN_ZR = 1 << 7, /* New 3DS only */
	PORT_BTN_UP = 1 << 8, /* D-pad or Circle Pad */
	PORT_BTN_DOWN = 1 << 9,
	PORT_BTN_LEFT = 1 << 10,
	PORT_BTN_RIGHT = 1 << 11,
	PORT_BTN_SELECT = 1 << 12,
	PORT_BTN_START = 1 << 13, /* reserved: opens the pause menu, cannot be mapped */
	PORT_BTN_TOUCH = 1 << 14, /* the stylus touches the lower screen */
	PORT_BTN_CSTICK_UP = 1 << 15, /* the C-stick: New 3DS only (audit KS-63) */
	PORT_BTN_CSTICK_DOWN = 1 << 16,
	PORT_BTN_CSTICK_LEFT = 1 << 17,
	PORT_BTN_CSTICK_RIGHT = 1 << 18,
	/* Optional distinct directions. Keep the legacy combined direction bits. */
	PORT_BTN_CPAD_UP = 1 << 19,
	PORT_BTN_CPAD_DOWN = 1 << 20,
	PORT_BTN_CPAD_LEFT = 1 << 21,
	PORT_BTN_CPAD_RIGHT = 1 << 22,
	PORT_BTN_DPAD_UP = 1 << 23,
	PORT_BTN_DPAD_DOWN = 1 << 24,
	PORT_BTN_DPAD_LEFT = 1 << 25,
	PORT_BTN_DPAD_RIGHT = 1 << 26,
};

typedef struct PortButtonName {
	const char *name;
	uint32_t bit;
} PortButtonName;

static const PortButtonName PORT_BUTTON_NAMES[] = {
	{"A", PORT_BTN_A}, {"B", PORT_BTN_B}, {"X", PORT_BTN_X}, {"Y", PORT_BTN_Y}, {"L", PORT_BTN_L}, {"R", PORT_BTN_R},
	{"ZL", PORT_BTN_ZL}, {"ZR", PORT_BTN_ZR}, {"UP", PORT_BTN_UP}, {"DOWN", PORT_BTN_DOWN}, {"LEFT", PORT_BTN_LEFT},
	{"RIGHT", PORT_BTN_RIGHT}, {"SELECT", PORT_BTN_SELECT}, {"START", PORT_BTN_START},
	{"CSTICK_UP", PORT_BTN_CSTICK_UP}, {"CSTICK_DOWN", PORT_BTN_CSTICK_DOWN}, {"CSTICK_LEFT", PORT_BTN_CSTICK_LEFT},
	{"CSTICK_RIGHT", PORT_BTN_CSTICK_RIGHT},
	{"CPAD_UP", PORT_BTN_CPAD_UP},
	{"CPAD_DOWN", PORT_BTN_CPAD_DOWN},
	{"CPAD_LEFT", PORT_BTN_CPAD_LEFT},
	{"CPAD_RIGHT", PORT_BTN_CPAD_RIGHT},
	{"DPAD_UP", PORT_BTN_DPAD_UP},
	{"DPAD_DOWN", PORT_BTN_DPAD_DOWN},
	{"DPAD_LEFT", PORT_BTN_DPAD_LEFT},
	{"DPAD_RIGHT", PORT_BTN_DPAD_RIGHT},
};
#define PORT_BUTTON_NAME_COUNT (sizeof PORT_BUTTON_NAMES / sizeof PORT_BUTTON_NAMES[0])
#endif
