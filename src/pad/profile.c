// SPDX-License-Identifier: GPL-3.0-or-later
#include "pad/profile.h"

// XINPUT_GAMEPAD's bits, by output.
static const uint16_t BITS[PAD_LT] = { 0x0001, 0x0002, 0x0004, 0x0008, 0x0010, 0x0020, 0x0040, 0x0080, 0x0100, 0x0200, 0, 0x1000, 0x2000, 0x4000, 0x8000 };

// tools/database.py makes it, from SDL_GameControllerDB: the ways there are, and the one each model has.
typedef struct {
	uint16_t vendor, product;
	uint16_t way;
} Known;
#include "database.inc"

enum { FULL = 65535, MIDDLE = 32768 };

static uint32_t number_of(const uint8_t *bytes) { return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3]; }

const Profile *profile_find(const Profile *profiles, uint32_t count, uint32_t model, uint32_t title)
{
	const Profile *found = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t its = number_of(profiles[i].title);
		if (number_of(profiles[i].model) == model && (its == title || (!its && !found)))
			found = &profiles[i];
	}
	return found;
}

static void from(Profile *profile, int output, uint8_t kind, uint8_t index)
{
	profile->from[output][0] = kind;
	profile->from[output][1] = index;
}

static void start_from(int way, uint32_t model, Profile *profile)
{
	*profile = (Profile){ .model = { (uint8_t)(model >> 24), (uint8_t)(model >> 16), (uint8_t)(model >> 8), (uint8_t)model }, .dead = { 20, 20 }, .rumble = 100 };
	for (int i = 0; i < PAD_OUTPUTS; i++)
		from(profile, i, WAYS[way][i][0], WAYS[way][i][1]);
}

void profile_xbox(uint32_t model, Profile *profile) { start_from(XBOX_WAY, model, profile); }

bool profile_known(uint32_t model, const HidLayout *layout, Profile *profile)
{
	uint32_t low = 0, high = KNOWN_COUNT;
	while (low < high) {
		const uint32_t middle = (low + high) / 2;
		if (((uint32_t)KNOWN[middle].vendor << 16 | KNOWN[middle].product) < model)
			low = middle + 1;
		else
			high = middle;
	}
	const bool known = low < KNOWN_COUNT && ((uint32_t)KNOWN[low].vendor << 16 | KNOWN[low].product) == model;
	start_from(known ? KNOWN[low].way : USUAL_WAY, model, profile);
	if (known)
		return true;
	profile->flags = PROFILE_GUESSED;
	if (!layout->hat.size && layout->buttons[HID_DPAD].size) {
		static const uint8_t DPAD[4] = { 0, 1, 3, 2 }; // up, down, left, right
		for (int i = 0; i < 4; i++)
			from(profile, PAD_UP + i, FROM_BUTTON, (uint8_t)(HID_DPAD + DPAD[i]));
	}
	return false;
}

// From 0 to FULL, in 32 bits.
static uint32_t share_of(const HidField *field, int32_t value)
{
	uint32_t range = (uint32_t)field->high - (uint32_t)field->low;
	uint32_t way = value <= field->low ? 0 : value >= field->high ? range : (uint32_t)value - (uint32_t)field->low;
	while (range > FULL) {
		range >>= 1;
		way >>= 1;
	}
	return way * FULL / range;
}

static bool hat_points(const HidField *hat, int32_t value, uint8_t direction)
{
	static const uint8_t EIGHT[8] = { 1, 3, 2, 6, 4, 12, 8, 9 };
	const uint32_t at = (uint32_t)value - (uint32_t)hat->low, count = (uint32_t)hat->high - (uint32_t)hat->low;
	if (at > count || at > 7)
		return false; // let go
	return EIGHT[count == 3 ? at * 2 : at] & direction;
}

// From 0 to FULL: how far it's pressed or moved.
static bool read_source(const uint8_t *source, const HidLayout *layout, const uint8_t *report, uint32_t length, uint32_t *share)
{
	const uint8_t kind = source[0], index = source[1];
	int32_t value;
	*share = 0;
	switch (kind) {
	case FROM_BUTTON:
		if (index >= HID_BUTTONS || !hid_read(layout, &layout->buttons[index], report, length, &value))
			return false;
		*share = layout->buttons[index].size == 1 ? (value ? FULL : 0) : share_of(&layout->buttons[index], value);
		return true;
	case FROM_HAT:
		if (!hid_read(layout, &layout->hat, report, length, &value))
			return false;
		*share = hat_points(&layout->hat, value, index) ? FULL : 0;
		return true;
	case FROM_AXIS:
	case FROM_AXIS_BACK:
	case FROM_AXIS_UPPER:
	case FROM_AXIS_LOWER: {
		if (index >= layout->axis_count || !hid_read(layout, &layout->axes[index], report, length, &value))
			return false;
		const uint32_t all = share_of(&layout->axes[index], value);
		if (kind == FROM_AXIS)
			*share = all;
		else if (kind == FROM_AXIS_BACK)
			*share = FULL - all;
		else if (kind == FROM_AXIS_UPPER)
			*share = all > MIDDLE ? (all - MIDDLE) * 2 + 1 : 0;
		else
			*share = all < MIDDLE - 1 ? (MIDDLE - 1 - all) * 2 + 1 : 0;
		return true;
	}
	default: return false;
	}
}

static int16_t stick_of(uint32_t share) { return (int16_t)((int32_t)share - MIDDLE); }

bool profile_apply(const Profile *profile, const HidLayout *layout, const uint8_t *report, uint32_t length, PadState *state)
{
	PadState next = { 0 };
	bool any = false; // the report with the buttons is the one with everything else
	uint32_t share;
	for (int i = 0; i < PAD_LT; i++) {
		if (!read_source(profile->from[i], layout, report, length, &share))
			continue;
		any = true;
		if (share <= FULL / 2)
			continue;
		if (i == PAD_GUIDE)
			next.guide = 1;
		else
			next.buttons |= BITS[i];
	}
	if (read_source(profile->from[PAD_LT], layout, report, length, &share))
		next.left_trigger = (uint8_t)(share >> 8);
	if (read_source(profile->from[PAD_RT], layout, report, length, &share))
		next.right_trigger = (uint8_t)(share >> 8);
	int16_t *const sticks[] = { &next.left_x, &next.left_y, &next.right_x, &next.right_y };
	for (int i = 0; i < 4; i++) {
		if (read_source(profile->from[PAD_LX + i], layout, report, length, &share))
			*sticks[i] = stick_of(share);
	}
	if (!any)
		return false;
	pad_dead_zones(profile, &next);
	*state = next;
	return true;
}

bool pad_moved(const HidLayout *layout, const uint8_t *report, uint32_t length, uint32_t rest[HID_AXES], PadMoved *moved)
{
	*moved = (PadMoved){ 0 };
	uint32_t share;
	bool any = false;
	for (uint8_t i = 0; i < HID_BUTTONS; i++) {
		const uint8_t from[2] = { FROM_BUTTON, i };
		if (!read_source(from, layout, report, length, &share))
			continue;
		any = true;
		if (share > FULL / 2 && !moved->button[0])
			moved->button[0] = FROM_BUTTON, moved->button[1] = i;
	}
	for (uint8_t way = 1; way <= 8; way = (uint8_t)(way << 1)) {
		const uint8_t from[2] = { FROM_HAT, way };
		if (!read_source(from, layout, report, length, &share))
			continue;
		any = true;
		if (share && !moved->button[0])
			moved->button[0] = FROM_HAT, moved->button[1] = way;
	}
	uint32_t farthest = FULL / 8 * 3;
	for (uint8_t i = 0; any && i < layout->axis_count; i++) {
		const uint8_t from[2] = { FROM_AXIS, i };
		if (!read_source(from, layout, report, length, &share))
			continue;
		if (!rest[i])
			rest[i] = share + 1;
		const uint32_t was = rest[i] - 1, way = share > was ? share - was : was - share;
		if (way <= farthest)
			continue;
		farthest = way;
		// A trigger rests at one end, and a stick in the middle.
		moved->axis[0] = was <= FULL / 4 ? FROM_AXIS : was >= FULL / 4 * 3 ? FROM_AXIS_BACK : share > was ? FROM_AXIS_UPPER : FROM_AXIS_LOWER;
		moved->axis[1] = i;
	}
	return any;
}

static uint32_t root_of(uint32_t square)
{
	uint32_t root = 0;
	for (uint32_t bit = 1u << 15; bit; bit >>= 1) {
		if ((root | bit) * (root | bit) <= square)
			root |= bit;
	}
	return root;
}

// From the dead zone's edge, it goes from nothing to all.
static void dead_zone(uint8_t dead, int16_t *x, int16_t *y)
{
	if (!dead)
		return;
	const int32_t zone = dead * 128;
	const uint32_t across = (uint32_t)(*x < 0 ? -(int32_t)*x : *x), up = (uint32_t)(*y < 0 ? -(int32_t)*y : *y);
	const int32_t way = (int32_t)root_of(across * across + up * up);
	if (way <= zone) {
		*x = *y = 0;
		return;
	}
	// Each product stays within 32 bits, as the plug-in has no larger division.
	enum { ONE = 1 << 14, MOST = 32767 };
	const int32_t share = (way - zone) * ONE / (MOST - zone);
	const int32_t scale = (share > ONE * 3 / 2 ? ONE * 3 / 2 : share) * MOST / way;
	const int32_t new_x = *x * scale / ONE, new_y = *y * scale / ONE;
	*x = (int16_t)(new_x > MOST ? MOST : new_x < -MOST ? -MOST : new_x);
	*y = (int16_t)(new_y > MOST ? MOST : new_y < -MOST ? -MOST : new_y);
}

void pad_dead_zones(const Profile *profile, PadState *state)
{
	dead_zone(profile->dead[0], &state->left_x, &state->left_y);
	dead_zone(profile->dead[1], &state->right_x, &state->right_y);
}

int profile_file_count(const uint8_t *file, uint32_t length)
{
	for (uint32_t i = 0; i < PROFILE_FILE_HEADER; i++) {
		if (i >= length || file[i] != (uint8_t)PROFILE_FILE_MAGIC[i])
			return -1;
	}
	length -= PROFILE_FILE_HEADER;
	return length % sizeof(Profile) || length / sizeof(Profile) > PROFILES_MAX ? -1 : (int)(length / sizeof(Profile));
}

static void button(HidLayout *layout, int index, uint32_t byte, uint32_t bit, uint8_t report)
{
	layout->buttons[index] = (HidField){ (uint16_t)(byte * 8 + bit), 1, report, 0, 1 };
}

bool pad_special_layout(uint32_t model, HidLayout *layout)
{
	enum { DUALSHOCK_3 = 0x054C0268, SWITCH_PRO = 0x057E2009 };
	if (model == DUALSHOCK_3) {
		// Its descriptor only numbers the bytes. Buttons in its own order: select, L3, R3, start, D-pad, L2, R2, L1, R1, shapes, PS.
		*layout = (HidLayout){ .axis_count = 6, .has_ids = true, .is_pad = true };
		for (int i = 0; i < 17; i++)
			button(layout, i, 1 + (uint32_t)i / 8, (uint32_t)i % 8, 1);
		static const uint8_t AXES[6] = { 5, 6, 7, 8, 17, 18 }; // sticks, L2 and R2
		for (int i = 0; i < 6; i++)
			layout->axes[i] = (HidField){ (uint16_t)(AXES[i] * 8), 8, 1, 0, 255 };
		return true;
	}
	if (model == SWITCH_PRO) {
		// The full report, 0x30, which its descriptor doesn't describe. Three bytes of buttons, and sticks of 12 bits.
		*layout = (HidLayout){ .axis_count = 4, .has_ids = true, .is_pad = true };
		for (int i = 0; i < 24; i++)
			button(layout, i, 2 + (uint32_t)i / 8, (uint32_t)i % 8, 0x30);
		for (int i = 0; i < 4; i++)
			layout->axes[i] = (HidField){ (uint16_t)(5 * 8 + i * 12), 12, 0x30, 500, 3500 };
		return true;
	}
	return false;
}
