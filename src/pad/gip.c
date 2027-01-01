// SPDX-License-Identifier: GPL-3.0-or-later
// As Microsoft's "GIP" specification (MS-GIPUSB), Linux's xpad and Jacckii's Xbox360-Series-Controllers-Native describe it.
#include "pad/gip.h"

enum {
	ACKNOWLEDGE = 0x01,
	ANNOUNCE = 0x02,
	POWER = 0x05,
	AUTHENTICATE = 0x06,
	VIRTUAL_KEY = 0x07,
	RUMBLE = 0x09,
	LED = 0x0A,
	INPUT = 0x20,
	INTERNAL = 0x20, // among the options, with the two below
	WANTS_ANSWER = 0x10,
	CHUNKED = 0x80,
	HEADER = 4,
	INPUT_BYTES = 14,
	TRIGGER_MOST = 1023,
};

typedef struct {
	uint16_t vendor, product; // 0 for all
	uint8_t length;
	uint8_t packet[13];
} Wake;

static const Wake WAKE[] = {
	{ 0, 0, 5, { POWER, INTERNAL, 0, 1, 0 } },
	// The One S and the Series wait for one more.
	{ 0x045E, 0x02EA, 5, { POWER, INTERNAL, 0, 15, 6 } },
	{ 0x045E, 0x0B00, 5, { POWER, INTERNAL, 0, 15, 6 } },
	{ 0, 0, 7, { LED, INTERNAL, 0, 3, 0, 1, 20 } },
	// PDP's say nothing until they're told that all went well.
	{ 0x0E6F, 0, 6, { AUTHENTICATE, INTERNAL, 0, 2, 1, 0 } },
	// PowerA's first ones wait for a rumble, and its end.
	{ 0x24C6, 0, 13, { RUMBLE, 0, 0, 9, 0, 15, 0, 0, 29, 29, 255, 0, 0 } },
	{ 0x24C6, 0, 13, { RUMBLE, 0, 0, 9, 0, 15, 0, 0, 0, 0, 0, 0, 0 } },
};

uint32_t gip_wake(uint32_t model, uint32_t step, uint8_t sequence, uint8_t packet[GIP_PACKET_MAX])
{
	for (uint32_t i = 0; i < sizeof WAKE / sizeof *WAKE; i++) {
		const Wake *const one = &WAKE[i];
		if ((one->vendor && one->vendor != model >> 16) || (one->product && one->product != (model & 0xFFFF)) || step--)
			continue;
		for (uint32_t j = 0; j < one->length; j++)
			packet[j] = one->packet[j];
		packet[2] = sequence;
		return one->length;
	}
	return 0;
}

void gip_layout(HidLayout *layout)
{
	*layout = (HidLayout){ .axis_count = 6, .is_pad = true };
	for (int i = 0; i <= 16; i++)
		layout->buttons[i] = (HidField){ .bit = (uint16_t)(i < 16 ? i : INPUT_BYTES * 8), .size = 1, .high = 1 };
	for (int i = 0; i < 4; i++)
		layout->axes[i] = (HidField){ .bit = (uint16_t)(48 + i * 16), .size = 16, .low = -32768, .high = 32767 };
	for (int i = 0; i < 2; i++)
		layout->axes[4 + i] = (HidField){ .bit = (uint16_t)(16 + i * 16), .size = 16, .high = TRIGGER_MOST };
}

GipNews gip_take(const uint8_t *packet, uint32_t length, uint8_t report[GIP_REPORT], uint8_t reply[GIP_PACKET_MAX], uint32_t *reply_length)
{
	*reply_length = 0;
	if (length < HEADER)
		return GIP_OTHER;
	const uint8_t command = packet[0], options = packet[1];
	// Seven bits in each byte, and another byte as long as the eighth is set.
	uint32_t at = 3, size = 0;
	for (uint32_t shift = 0; at < length && shift < 21; shift += 7) {
		const uint8_t part = packet[at++];
		size |= (uint32_t)(part & 0x7F) << shift;
		if (!(part & 0x80))
			break;
	}
	const bool whole = !(options & CHUNKED) && size <= length - at;
	if (options & WANTS_ANSWER && whole) {
		const uint8_t answer[13] = { ACKNOWLEDGE, INTERNAL, packet[2], 9, 0, command, INTERNAL, (uint8_t)size, (uint8_t)(size >> 8), 0, 0, 0, 0 };
		for (uint32_t i = 0; i < sizeof answer; i++)
			reply[i] = answer[i];
		*reply_length = sizeof answer;
	}
	if (!whole)
		return GIP_OTHER;
	if (command == ANNOUNCE)
		return GIP_HELLO;
	if (command == VIRTUAL_KEY && size >= 1) {
		report[INPUT_BYTES] = packet[at] & 1;
		return GIP_STATE;
	}
	if (command == INPUT && !(options & INTERNAL) && size >= INPUT_BYTES) {
		for (uint32_t i = 0; i < INPUT_BYTES; i++)
			report[i] = packet[at + i];
		return GIP_STATE;
	}
	return GIP_OTHER;
}

uint32_t gip_rumble(uint8_t left, uint8_t right, uint8_t sequence, uint8_t packet[GIP_PACKET_MAX])
{
	// All four motors, without those in the triggers, until it's told otherwise.
	const uint8_t whole[13] = { RUMBLE, 0, sequence, 9, 0, 15, 0, 0, left, right, 255, 0, 235 };
	for (uint32_t i = 0; i < sizeof whole; i++)
		packet[i] = whole[i];
	return sizeof whole;
}
