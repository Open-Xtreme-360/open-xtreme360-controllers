// SPDX-License-Identifier: GPL-3.0-or-later
// Origin: https://github.com/EinTim23/hiddriver360 (GPL-3.0)
// Origin: https://github.com/Jacckii/Xbox360-Series-Controllers-Native (GPL-3.0)
// Shows the controllers to games: XAM, the console's own software, is told of each, and the three functions that read one,
// describe it and make it rumble are answered here for ours.
//
// As EinTim23's hiddriver360 and Jacckii's Xbox360-Series-Controllers-Native do (GPL-3.0), for kernel 17559. XAM holds its
// locks while it reads a controller, so the three never call it; the driver's thread does.
#include "driver.h"

enum {
	ORDINAL_READ_STATE = 486,           // XInputdReadState, xboxkrnl.exe
	ORDINAL_SET_STATE = 402,            // XamInputSetState, xam.xex
	ORDINAL_GET_CAPABILITIES_EX = 685, // XamInputGetCapabilitiesEx, xam.xex
	FIRST_CONTEXT = 0x10000005,
	FIRST_ID = (int32_t)0xA7553952,
	NO_USER = 0xFF,
	NOT_CONNECTED = 1167, // ERROR_DEVICE_NOT_CONNECTED
	GUIDE_SHORT_MS = 2000, // held for longer, it isn't for us
	GUIDE_AGAIN_MS = 700,
};

#define BIND_DEVICE 0x816D9060u
#define INPUT_CALLBACKS ((const volatile uint32_t *)0x80189EA0) // what the kernel calls in XAM

// XINPUT_GAMEPAD
typedef struct {
	uint16_t buttons;
	uint8_t left_trigger, right_trigger;
	int16_t left_x, left_y, right_x, right_y;
} Gamepad;

typedef struct {
	uint8_t type, subtype;
	uint16_t flags;
	Gamepad gamepad;
	uint16_t motors[2];
	uint32_t model; // the maker's number and the model's
} Capabilities;

typedef uint32_t (*ReadState)(uint32_t context, uint32_t *packet, Gamepad *gamepad, uint32_t *unknown);
typedef uint32_t (*GetCapabilities)(uint32_t unknown, uint32_t user, uint32_t flags, Capabilities *capabilities);
typedef uint32_t (*SetState)(uint32_t user, uint32_t flags, const uint16_t *motors, uint8_t amplitude, uint8_t frequency, uint8_t offset);

static int32_t (*bind_device)(uint32_t id, uint32_t context, uint32_t category, uint32_t leaves, uint8_t *user);
static void (*guide_pressed)(uint32_t context, uint32_t zero, uint32_t other_zero);
static Detour read_detour, capabilities_detour, set_detour;
static ReadState read_original;
static GetCapabilities capabilities_original;
static SetState set_original;

static struct {
	volatile uint32_t user;
	uint32_t packet;
	Gamepad last;
	uint32_t guide_ms, since_guide_ms;
} shown[PADS];

static uint32_t place_by_user(uint32_t user)
{
	user &= 0xFF;
	if (user == NO_USER) // whoever there is
		user = 0;
	for (uint32_t i = 0; i < PADS; i++) {
		if (pads_seen[i].bound && shown[i].user == user)
			return i;
	}
	return PADS;
}

static uint32_t read_state(uint32_t context, uint32_t *packet, Gamepad *gamepad, uint32_t *unknown)
{
	const uint32_t i = context - FIRST_CONTEXT;
	if (i >= PADS || !pads_seen[i].bound || !gamepad)
		return read_original(context, packet, gamepad, unknown);
	const PadState *const state = &pads_seen[i].states[pads_seen[i].newest];
	Gamepad now = { 0 };
	if (pads_seen[i].present && !(driver_link.quiet >> i & 1))
		now = (Gamepad){ state->buttons, state->left_trigger, state->right_trigger, state->left_x, state->left_y, state->right_x, state->right_y };
	const uint32_t *const a = (const uint32_t *)(const void *)&now, *const b = (const uint32_t *)(const void *)&shown[i].last;
	if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) {
		shown[i].last = now;
		shown[i].packet++;
	}
	*gamepad = now;
	if (packet)
		*packet = shown[i].packet;
	if (unknown)
		*unknown = 0;
	return 0;
}

static uint32_t get_capabilities(uint32_t unknown, uint32_t user, uint32_t flags, Capabilities *capabilities)
{
	const uint32_t status = capabilities_original(unknown, user, flags, capabilities);
	const uint32_t i = place_by_user(user);
	if (status != NOT_CONNECTED || !capabilities || i == PADS)
		return status;
	// All of a common controller, with its two motors.
	*capabilities = (Capabilities){ 1, 1, 0, { 0xF3FF, 0xFF, 0xFF, -64, -64, -64, -64 }, { 0xFFFF, 0xFFFF }, driver_link.pads[i].model };
	return 0;
}

static uint32_t set_state(uint32_t user, uint32_t flags, const uint16_t *motors, uint8_t amplitude, uint8_t frequency, uint8_t offset)
{
	const uint32_t status = set_original(user, flags, motors, amplitude, frequency, offset);
	const uint32_t i = place_by_user(user);
	if (i == PADS)
		return status;
	if (motors) {
		const uint8_t left = (uint8_t)(motors[0] * 100u / 0xFFFF), right = (uint8_t)(motors[1] * 100u / 0xFFFF);
		if (left != pads_seen[i].rumble[0] || right != pads_seen[i].rumble[1]) {
			pads_seen[i].rumble[0] = left;
			pads_seen[i].rumble[1] = right;
			__sync_synchronize();
			pads_seen[i].rumble_waits = true;
		}
	}
	return status == NOT_CONNECTED ? 0 : status;
}

static void tell_console(uint32_t i, bool present)
{
	uint8_t user = NO_USER;
	(void)bind_device((uint32_t)FIRST_ID + i, FIRST_CONTEXT + i, 0, !present, present ? &user : NULL);
	shown[i].user = user;
	shown[i].guide_ms = 0;
	driver_link.pads[i].user = user;
	__sync_synchronize();
	pads_seen[i].bound = present;
}

// On letting go of it after a short press, as the console's own controllers.
static void follow_guide(uint32_t i)
{
	const bool pressed = pads_seen[i].states[pads_seen[i].newest].guide && !(driver_link.quiet >> i & 1);
	shown[i].since_guide_ms += TICK_MS;
	if (pressed) {
		shown[i].guide_ms += TICK_MS;
		return;
	}
	const uint32_t held = shown[i].guide_ms;
	shown[i].guide_ms = 0;
	if (held && held < GUIDE_SHORT_MS && shown[i].since_guide_ms >= GUIDE_AGAIN_MS && guide_pressed) {
		shown[i].since_guide_ms = 0;
		guide_pressed(FIRST_CONTEXT + i, 0, 0);
	}
}

void xinput_tick(void)
{
	bool waits = false;
	for (uint32_t i = 0; i < PADS; i++) {
		const bool present = pads_seen[i].present;
		if (present != pads_seen[i].bound)
			tell_console(i, present);
		if (present)
			follow_guide(i);
		waits |= pads_seen[i].rumble_waits;
	}
	if (waits)
		usbd_send_waiting();
}

bool xinput_open(void)
{
	void *const read = find_export("xboxkrnl.exe", ORDINAL_READ_STATE);
	void *const capabilities = find_export("xam.xex", ORDINAL_GET_CAPABILITIES_EX);
	void *const set = find_export("xam.xex", ORDINAL_SET_STATE);
	const uint32_t *const bind = (const uint32_t *)BIND_DEVICE;
	if (!read || !capabilities || !set || bind[0] != 0x7C8B2378 || bind[1] != 0x7CA42B78)
		return false;
	*(const void **)&bind_device = bind;
	if (INPUT_CALLBACKS[4] == BIND_DEVICE && INPUT_CALLBACKS[3] >> 24 == 0x81)
		*(const void **)&guide_pressed = (const void *)INPUT_CALLBACKS[3];
	*(void **)&read_original = detour_prepare(&read_detour, 0, read);
	*(void **)&capabilities_original = detour_prepare(&capabilities_detour, 1, capabilities);
	*(void **)&set_original = detour_prepare(&set_detour, 2, set);
	if (!read_original || !capabilities_original || !set_original)
		return false;
	detour_place(&read_detour, (void *)read_state);
	detour_place(&capabilities_detour, (void *)get_capabilities);
	detour_place(&set_detour, (void *)set_state);
	return true;
}

void xinput_close(void)
{
	for (uint32_t i = 0; i < PADS; i++) {
		if (pads_seen[i].bound)
			tell_console(i, false);
	}
	detour_remove(&set_detour);
	detour_remove(&capabilities_detour);
	detour_remove(&read_detour);
	sleep_ms(200); // until no one is in the middle of them
}
