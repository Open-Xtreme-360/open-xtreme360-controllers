// SPDX-License-Identifier: GPL-3.0-or-later
// What the driver shows of itself, in its own memory, to the launcher, which also maps them. C, as the driver is.
#pragma once
#include "pad/profile.h"

#ifdef __cplusplus
extern "C" {
#endif

// The first seven fields are those of any resident plug-in, as the launcher's docs/plugins.md says.
#define RESIDENT_MAGIC "xtreme360 plugin" // 16 characters, without the closing zero

enum {
	RESIDENT_FORMAT = 1,
	RESIDENT_STARTING = 0,
	RESIDENT_READY = 1,
	RESIDENT_UNSUPPORTED = 2, // it changed nothing in this console
	RESIDENT_GONE = 3,        // put everything back and is about to unload
};

// Raise it with any change below.
#define DRIVER_VERSION 3u

enum {
	PADS = 4,
	PAD_REPORT = 64,
	PAD_DESCRIPTOR = 1024,
};

enum { PAD_NONE = 0, PAD_HID = 1, PAD_XBOX = 2 };

typedef struct {
	volatile uint32_t kind;  // PAD_NONE: nothing here
	volatile uint32_t model; // the maker's number and the model's
	volatile uint32_t stage; // how far it came, for the log
	volatile uint32_t user;  // which player it is, from 0; 0xFF for none
	volatile uint32_t descriptor_bytes;
	volatile uint32_t reports; // one more with each
	volatile uint32_t moved;   // while it's quiet, what's held: the four bytes of PadMoved, the first one the most significant
	Profile profile;           // the one in use
	uint8_t descriptor[PAD_DESCRIPTOR];
	uint8_t report[PAD_REPORT];
} PadShown;

typedef struct {
	char magic[16];
	uint32_t format;
	volatile uint32_t state;
	volatile uint32_t quit;  // launcher: put everything back and unload
	volatile uint32_t beats; // one more each second
	volatile uint32_t hold;  // launcher: about to start another title, so begin nothing that it would get in the way of
	volatile uint32_t busy;  // in the middle of that, so the title has to wait

	uint32_t version;
	volatile uint32_t refused;  // where it gave up, if it's unsupported
	volatile uint32_t unlocked; // controllers in Xbox 360 mode are let in
	volatile uint32_t parked;   // devices no driver took
	volatile uint32_t offers;   // times those were offered again
	volatile uint32_t restarts; // devices another driver had turned down, and that were started again
	volatile uint32_t quiet;    // launcher, to map them: the pads to keep from every game and screen a bit each; cleared when the title changes
	volatile uint32_t profile_changes; // one more once the profiles below are others
	volatile uint32_t profile_count;
	Profile profiles[PROFILES_MAX];
	PadShown pads[PADS];
} DriverLink;

#ifdef __cplusplus
}
#endif
