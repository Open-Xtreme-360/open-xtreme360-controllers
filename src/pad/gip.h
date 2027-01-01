// SPDX-License-Identifier: GPL-3.0-or-later
// What Xbox One and Series controllers say over a cable, in Microsoft's Game Input Protocol. C, as the driver is.
#pragma once
#include "pad/hid.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
	GIP_PACKET_MAX = 64,
	// As its USB interface says: class, subclass and protocol.
	GIP_INTERFACE = 0xFF47D0,
	GIP_REPORT = 15, // its buttons, triggers and sticks, and a byte for the Xbox button, which comes apart
};

// The packets that wake the controller up, in order: writes the one at step, and returns its length, or 0 past the last.
uint32_t gip_wake(uint32_t model, uint32_t step, uint8_t sequence, uint8_t packet[GIP_PACKET_MAX]);

typedef enum { GIP_OTHER, GIP_HELLO, GIP_STATE } GipNews;

// What gip_take writes, as if a descriptor had said it.
void gip_layout(HidLayout *layout);

// Takes what it sent. After GIP_HELLO it has to be woken up; after GIP_STATE, report has what's new. If it wants an answer,
// writes it to reply and its length to reply_length, which is 0 otherwise.
GipNews gip_take(const uint8_t *packet, uint32_t length, uint8_t report[GIP_REPORT], uint8_t reply[GIP_PACKET_MAX], uint32_t *reply_length);

// Each motor from 0 to 100.
uint32_t gip_rumble(uint8_t left, uint8_t right, uint8_t sequence, uint8_t packet[GIP_PACKET_MAX]);

#ifdef __cplusplus
}
#endif
