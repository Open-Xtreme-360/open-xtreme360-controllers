// SPDX-License-Identifier: GPL-3.0-or-later
// What a USB HID controller's report descriptor says about its reports. C with no memory of its own and no floating point,
// as the driver reads it inside the kernel.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	HID_AXES = 8,     // X, Y, Z, Rx, Ry, Rz, then sliders, in this order, as the profiles number them
	HID_BUTTONS = 36, // the last four are a D-pad made of buttons: up, down, right and left
	HID_DPAD = 32,
};

// A number somewhere in a report. Its size is 0 if the controller has none.
typedef struct {
	uint16_t bit; // from the report's start, after its id
	uint8_t size; // in bits, up to 32
	uint8_t report;
	int32_t low, high;
} HidField;

typedef struct {
	HidField axes[HID_AXES];
	HidField buttons[HID_BUTTONS];
	HidField hat;
	uint8_t axis_count;
	bool has_ids; // its reports begin with their id
	bool is_pad;  // a game pad or a joystick, by its own account
} HidLayout;

// False if it makes no sense or isn't a game controller's.
bool hid_parse(const uint8_t *descriptor, uint32_t length, HidLayout *layout);

// False if this report doesn't have it.
bool hid_read(const HidLayout *layout, const HidField *field, const uint8_t *report, uint32_t length, int32_t *value);

#ifdef __cplusplus
}
#endif
