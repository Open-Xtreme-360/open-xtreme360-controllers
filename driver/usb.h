// SPDX-License-Identifier: GPL-3.0-or-later
// The controllers on the USB ports, from the moment one is plugged in until it's gone.
//
// Usbd, the kernel's USB driver, takes no locks: all here but usb_is_free runs in a DPC on its own processor, which is
// where it calls its drivers.
#pragma once
#include "pad/link.h"

typedef struct UsbTransfer {
	uint32_t endpoint; // written as it's opened
	int32_t (*done)(struct UsbTransfer *transfer, int32_t status);
	uint32_t saved_endpoint; // the same, before each use
	uint32_t cancel_link;
	uint8_t flags, state, controller, endpoint_index;
	void *buffer;
	uint32_t length;
} UsbTransfer;

typedef struct {
	UsbTransfer base;
	uint8_t reserved[4];
	uint8_t request_type, request, value[2], index[2], length[2];
} UsbControl;

// Usbd's calls. The tests have their own.
typedef struct {
	const uint8_t *(*device_descriptor)(void *node);
	const uint8_t *(*interface_descriptor)(void *node);
	const uint8_t *(*endpoint_descriptor)(void *node, int index, int type, int direction);
	void (*add_complete)(void *node, int32_t status);
	int32_t (*open_default)(void *node, UsbControl *transfer);
	int32_t (*open)(void *node, int type, int address, int packet_bytes, int interval, UsbTransfer *transfer);
	void (*queue)(void *node, void *transfer);
	void (*close_default)(void *node, void *transfer);
	void (*close)(void *node, void *transfer);
	void (*remove_complete)(void *node);
	void (*reset)(void *node, uint32_t again);
} Usbd;

extern Usbd usbd;
extern DriverLink driver_link;

// Usbd's, for the entry among its drivers.
uint32_t usb_match(const uint8_t *interface, const uint8_t *device);
void usb_add(void *node);
void usb_remove(void *node);

// Sends what waits to be sent, such as a rumble.
void usb_send_waiting(void);
// Gives every controller back to the console, as if it had just been plugged in.
void usb_give_back(void);

// No controller is left here.
bool usb_is_free(void);

// What the games read.
typedef struct {
	PadState states[2];
	volatile uint32_t newest; // which of them
	volatile bool present;    // it's plugged in and has said something
	volatile bool bound;      // the console knows of it, so its place can't be another's yet
	volatile uint8_t rumble[2]; // each motor, from 0 to 100
	volatile bool rumble_waits;
} PadSeen;
extern PadSeen pads_seen[PADS];

// One of the console's USB tree, whose places in its list say how they're linked.
typedef struct {
	uint32_t data, driver;
	uint8_t port; // the top bit when it's leaving, then its port in bits 2 to 4
	uint8_t unused[2];
	uint8_t kind; // in the low bits: a device, or one of a device's interfaces
	uint8_t unused_too;
	uint8_t parent, child, next; // NO_NODE if there's none
} UsbNode;
enum { NO_NODE = 0xFF };
// Those a driver recognized but turned down, such as controllers that failed the console's authentication. No more than max.
uint32_t usb_refused(const UsbNode *nodes, const UsbNode *root, const UsbNode **found, uint32_t max);

// The running game, for the profiles that are for one alone.
extern volatile uint32_t usb_title;
