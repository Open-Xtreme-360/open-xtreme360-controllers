// SPDX-License-Identifier: GPL-3.0-or-later
// Which of a controller's buttons and axes is each one of an Xbox 360 controller's. C, as the driver is.
#pragma once
#include "pad/hid.h"

#ifdef __cplusplus
extern "C" {
#endif

// The Xbox 360's side. Those before PAD_LT are on or off.
enum {
	PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_START, PAD_BACK, PAD_LS, PAD_RS, PAD_LB, PAD_RB, PAD_GUIDE, PAD_A, PAD_B, PAD_X, PAD_Y,
	PAD_LT, PAD_RT, PAD_LX, PAD_LY, PAD_RX, PAD_RY,
	PAD_OUTPUTS,
};

// The controller's side.
enum {
	FROM_NOTHING,
	FROM_BUTTON,    // index: as in HidLayout
	FROM_HAT,       // index: 1 up, 2 right, 4 down, 8 left
	FROM_AXIS,      // index: as in HidLayout
	FROM_AXIS_BACK, // the other way around
	FROM_AXIS_UPPER, // only the half above its middle
	FROM_AXIS_LOWER,
};

// Bytes only, so that it's the same in a file on the console and on a PC.
typedef struct {
	uint8_t model[4]; // the maker's number and the model's, the most significant byte first
	uint8_t title[4]; // the game it's for; 0 for all
	uint8_t dead[2];  // how much of each stick's way does nothing, in 255ths
	uint8_t rumble;   // in percent
	uint8_t flags;
	uint8_t from[PAD_OUTPUTS][2]; // kind and index
	uint8_t unused[2];
} Profile;

enum {
	PROFILE_GUESSED = 1, // no one said it's so for this model
	PROFILES_MAX = 64,
};

// What the console's games read: XINPUT_GAMEPAD, and the Xbox button.
typedef struct {
	uint16_t buttons;
	uint8_t left_trigger, right_trigger;
	int16_t left_x, left_y, right_x, right_y;
	uint16_t guide;
} PadState;

// The one in the file that fits best, or null: for this game, then for all.
const Profile *profile_find(const Profile *profiles, uint32_t count, uint32_t model, uint32_t title);

// What's known of this model, or a guess by its layout. False for a guess.
bool profile_known(uint32_t model, const HidLayout *layout, Profile *profile);

// An Xbox One or Series controller's, read as gip.h says.
void profile_xbox(uint32_t model, Profile *profile);

// Takes one report. False, leaving the state alone, if it isn't one of the controller's buttons.
bool profile_apply(const Profile *profile, const HidLayout *layout, const uint8_t *report, uint32_t length, PadState *state);

// What moves the sticks away from their middle, applied to any controller's.
void pad_dead_zones(const Profile *profile, PadState *state);

// What's held, for who maps it: a button or the D-pad, and an axis away from where it was, each as one of a profile's sources.
// rest is where each axis was, which the first call keeps if it begins with zeros. False if this isn't the buttons' report.
typedef struct {
	uint8_t button[2], axis[2];
} PadMoved;
bool pad_moved(const HidLayout *layout, const uint8_t *report, uint32_t length, uint32_t rest[HID_AXES], PadMoved *moved);

// Those whose reports aren't what their descriptor says, or that have none of use: Switch Pro and DualShock 3.
bool pad_special_layout(uint32_t model, HidLayout *layout);

// A file of profiles: its header and then each one.
enum { PROFILE_FILE_HEADER = 8 };
#define PROFILE_FILE_MAGIC "XPADPRF1"
// How many there are in it, or -1 if it isn't one.
int profile_file_count(const uint8_t *file, uint32_t length);

#ifdef __cplusplus
}
#endif
