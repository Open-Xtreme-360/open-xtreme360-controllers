// SPDX-License-Identifier: GPL-3.0-or-later
// After "Device Class Definition for HID 1.11", 6.2.2 and 8, and the HID Usage Tables.
#include "pad/hid.h"

enum {
	PAGE_DESKTOP = 0x01,
	PAGE_BUTTON = 0x09,
	USAGE_JOYSTICK = 0x04,
	USAGE_GAMEPAD = 0x05,
	USAGE_X = 0x30,
	USAGE_SLIDER = 0x36,
	USAGE_WHEEL = 0x38,
	USAGE_HAT = 0x39,
	USAGE_DPAD = 0x90,
	USAGES = 32,
	STACK = 4,
	REPORTS = 8,
	BITS_MAX = 64 * 8 * 8,
};

// An item's tag and type, without its size.
enum {
	ITEM_INPUT = 0x80,
	ITEM_COLLECTION = 0xA0,
	ITEM_PAGE = 0x04,
	ITEM_LOW = 0x14,
	ITEM_HIGH = 0x24,
	ITEM_SIZE = 0x74,
	ITEM_ID = 0x84,
	ITEM_COUNT = 0x94,
	ITEM_PUSH = 0xA4,
	ITEM_POP = 0xB4,
	ITEM_USAGE = 0x08,
	ITEM_USAGE_FIRST = 0x18,
	ITEM_USAGE_LAST = 0x28,
	ITEM_MASK = 0xFC,
	LONG_ITEM = 0xFE, // which no one has
};

typedef struct {
	uint32_t page, size, count, high_bits;
	int32_t low, high;
	uint8_t report;
} Globals;

typedef struct {
	HidLayout *layout;
	Globals now, pushed[STACK];
	uint32_t depth;
	uint32_t usages[USAGES], usage_count;
	struct {
		uint8_t id;
		uint32_t bits;
	} reports[REPORTS];
	uint32_t report_count;
} Parser;

static uint32_t *bits_of(Parser *parser, uint8_t id)
{
	for (uint32_t i = 0; i < parser->report_count; i++) {
		if (parser->reports[i].id == id)
			return &parser->reports[i].bits;
	}
	if (parser->report_count == REPORTS)
		return 0;
	parser->reports[parser->report_count].id = id;
	parser->reports[parser->report_count].bits = 0;
	return &parser->reports[parser->report_count++].bits;
}

static void add_usage(Parser *parser, uint32_t value, uint32_t bytes)
{
	if (parser->usage_count < USAGES)
		parser->usages[parser->usage_count++] = bytes == 4 ? value : parser->now.page << 16 | value;
}

static void keep(HidField *place, const HidField *field)
{
	if (!place->size)
		*place = *field;
}

static void place_field(HidLayout *layout, uint32_t usage, HidField *field)
{
	const uint32_t page = usage >> 16, id = usage & 0xFFFF;
	if (page == PAGE_BUTTON && id >= 1 && id <= HID_DPAD) {
		keep(&layout->buttons[id - 1], field);
	} else if (page == PAGE_DESKTOP && id >= USAGE_DPAD && id < USAGE_DPAD + 4) {
		keep(&layout->buttons[HID_DPAD + id - USAGE_DPAD], field);
	} else if (page == PAGE_DESKTOP && id == USAGE_HAT) {
		keep(&layout->hat, field);
	} else if (page == PAGE_DESKTOP && id >= USAGE_X && id < USAGE_WHEEL) {
		// Numbered by their usage for now. There can be two sliders.
		const uint32_t at = id - USAGE_X;
		keep(&layout->axes[id == USAGE_SLIDER && layout->axes[at].size ? at + 1 : at], field);
	}
}

static bool input(Parser *parser, uint32_t flags)
{
	const Globals *const now = &parser->now;
	uint32_t *const bits = bits_of(parser, now->report);
	if (!bits || now->size > 32 || now->count > BITS_MAX || now->size * now->count > BITS_MAX - *bits)
		return false;
	// Only numbers of their own: not padding, lists of what's pressed, or what changed since the last report.
	const bool variable = (flags & 1) == 0 && (flags & 2) != 0 && (flags & 4) == 0;
	for (uint32_t i = 0; variable && now->size && i < now->count && i < parser->usage_count; i++) {
		HidField field = { (uint16_t)(*bits + i * now->size), (uint8_t)now->size, now->report, now->low, now->high };
		// Some write 0 to 255 in one byte, which reads as 0 to -1.
		if (field.high < field.low && now->size < 32)
			field.high = (int32_t)(now->high_bits & ((1u << now->size) - 1));
		if (field.high > field.low)
			place_field(parser->layout, parser->usages[i], &field);
	}
	*bits += now->size * now->count;
	return true;
}

bool hid_parse(const uint8_t *descriptor, uint32_t length, HidLayout *layout)
{
	*layout = (HidLayout){ 0 };
	Parser parser = { .layout = layout };
	Globals *const now = &parser.now;
	uint32_t usage_first = 0;
	for (uint32_t at = 0; at < length;) {
		const uint32_t item = descriptor[at] & ITEM_MASK;
		const uint32_t bytes = (descriptor[at] & 3) == 3 ? 4 : descriptor[at] & 3;
		if (descriptor[at] == LONG_ITEM) {
			if (at + 1 >= length)
				return false;
			at += 3u + descriptor[at + 1];
			continue;
		}
		at++;
		if (bytes > length - at)
			return false;
		uint32_t value = 0;
		for (uint32_t i = 0; i < bytes; i++)
			value |= (uint32_t)descriptor[at + i] << (i * 8);
		at += bytes;
		const int32_t number = bytes == 1 ? (int8_t)value : bytes == 2 ? (int16_t)value : (int32_t)value;
		switch (item) {
		case ITEM_PAGE: now->page = value & 0xFFFF; break;
		case ITEM_LOW: now->low = number; break;
		case ITEM_HIGH:
			now->high = number;
			now->high_bits = value;
			break;
		case ITEM_SIZE: now->size = value; break;
		case ITEM_COUNT: now->count = value; break;
		case ITEM_ID:
			now->report = (uint8_t)value;
			layout->has_ids = true;
			break;
		case ITEM_PUSH:
			if (parser.depth == STACK)
				return false;
			parser.pushed[parser.depth++] = *now;
			break;
		case ITEM_POP:
			if (!parser.depth)
				return false;
			*now = parser.pushed[--parser.depth];
			break;
		case ITEM_USAGE: add_usage(&parser, value, bytes); break;
		case ITEM_USAGE_FIRST: usage_first = value; break;
		case ITEM_USAGE_LAST:
			for (uint32_t usage = usage_first; usage <= value && parser.usage_count < USAGES; usage++)
				add_usage(&parser, usage, bytes);
			break;
		case ITEM_COLLECTION:
			layout->is_pad |= parser.usage_count
				&& (parser.usages[0] == (PAGE_DESKTOP << 16 | USAGE_JOYSTICK) || parser.usages[0] == (PAGE_DESKTOP << 16 | USAGE_GAMEPAD));
			break;
		case ITEM_INPUT:
			if (!input(&parser, value))
				return false;
			break;
		default: break;
		}
		if ((item & 0x0C) == 0) // what's said of one field ends with it
			parser.usage_count = 0;
	}
	// The axes it has, close together.
	for (uint32_t i = 0; i < HID_AXES; i++) {
		if (layout->axes[i].size)
			layout->axes[layout->axis_count++] = layout->axes[i];
	}
	for (uint32_t i = layout->axis_count; i < HID_AXES; i++)
		layout->axes[i] = (HidField){ 0 };
	return layout->is_pad;
}

bool hid_read(const HidLayout *layout, const HidField *field, const uint8_t *report, uint32_t length, int32_t *value)
{
	if (!field->size || !length)
		return false;
	if (layout->has_ids) {
		if (report[0] != field->report)
			return false;
		report++;
		length--;
	}
	if ((uint32_t)field->bit + field->size > length * 8)
		return false;
	uint32_t bits = 0;
	for (uint32_t i = 0; i < field->size; i++) {
		const uint32_t at = field->bit + i;
		bits |= (uint32_t)(report[at / 8] >> (at % 8) & 1) << i;
	}
	if (field->low < 0 && field->size < 32 && bits >> (field->size - 1))
		bits |= ~0u << field->size;
	*value = (int32_t)bits;
	return true;
}
