// SPDX-License-Identifier: GPL-3.0-or-later
// The driver's place among the console's USB drivers. The addresses and rules are for kernel 17559, from Jacckii's
// Xbox360-Series-Controllers-Native and EinTim23's hiddriver360 (GPL-3.0).
#include "driver.h"

enum {
	ORDINAL_INITIALIZE_DPC = 0x6F,
	ORDINAL_INSERT_QUEUE_DPC = 0x7B,
	ORDINAL_EXECUTABLE_MODULE = 403, // a variable
	ORDINAL_RESET_UNRECOGNIZED = 890,
	PARKED_COUNT = 20,
	EVENT_AT = 0x1C, // in the context of the call that offers again
	TITLE_SETTLED_SECONDS = 8,
	OFFER_LIMIT_SECONDS = 10,
};

#define DRIVER_LIST ((Entry *)0x801A8048)
#define WIRELESS_DRIVER ((const Entry *)0x80172598)
#define USBD_DPC ((const volatile uint8_t *)0x801721D0)
#define PARKED ((const volatile uint32_t *)0x801A7FA0) // a device and a mask each
#define RESET_UNRECOGNIZED_AT 0x800D9BB8u
#define INTERFACE_DESCRIPTOR ((const uint32_t *)0x800D8500)

typedef struct Entry {
	struct Entry *next, *previous;
	uint32_t flags;
	void (*add)(void *node);
	void (*remove)(void *node);
	uint32_t (*match)(const uint8_t *interface, const uint8_t *device, struct Entry *self);
	void (*after_add)(void *node, uint32_t one, void *context);
} Entry;

typedef struct Dpc {
	uint16_t type;
	uint8_t inserted;
	uint8_t processor; // plus one
	void *links[2];
	void (*routine)(struct Dpc *dpc, void *context, void *one, void *two);
	void *context, *one, *two;
} Dpc;

_Static_assert(offsetof(UsbTransfer, buffer) == 20 && offsetof(UsbControl, request_type) == 32 && sizeof(UsbControl) == 40, "as Usbd reads them");

Usbd usbd;
static void (*initialize_dpc)(Dpc *dpc, void (*routine)(Dpc *, void *, void *, void *), void *context);
static uint32_t (*insert_dpc)(Dpc *dpc, void *one, void *two);
static Entry entry;
static volatile bool linked;
static Dpc link_dpc, unlink_dpc, give_back_dpc, send_dpc, offer_dpc;
static void (*reset_unrecognized)(void *context);
static const volatile HANDLE *executable_module;
static uint8_t offer_context[0x1000] __attribute__((aligned(16)));
static bool offering, offer_wanted;

static uint32_t match(const uint8_t *interface, const uint8_t *device, Entry *self)
{
	(void)self;
	return usb_match(interface, device);
}

static void link_entry(Dpc *dpc, void *context, void *one, void *two)
{
	(void)dpc, (void)context, (void)one, (void)two;
	entry.next = DRIVER_LIST->next;
	entry.previous = DRIVER_LIST;
	entry.next->previous = &entry;
	DRIVER_LIST->next = &entry;
	linked = true;
}

static void unlink_entry(Dpc *dpc, void *context, void *one, void *two)
{
	(void)dpc, (void)context, (void)one, (void)two;
	entry.previous->next = entry.next;
	entry.next->previous = entry.previous;
	linked = false;
}

static void give_back(Dpc *dpc, void *context, void *one, void *two)
{
	(void)dpc, (void)context, (void)one, (void)two;
	usb_give_back();
}

static void send_waiting(Dpc *dpc, void *context, void *one, void *two)
{
	(void)dpc, (void)context, (void)one, (void)two;
	usb_send_waiting();
}

static void offer_again(Dpc *dpc, void *context, void *one, void *two)
{
	(void)dpc, (void)context, (void)one, (void)two;
	reset_unrecognized(offer_context);
}

static void prepare(Dpc *dpc, void (*routine)(Dpc *, void *, void *, void *))
{
	initialize_dpc(dpc, routine, NULL);
	dpc->processor = USBD_DPC[3];
}

void usbd_send_waiting(void) { (void)insert_dpc(&send_dpc, NULL, NULL); }

static bool wait_until_linked_is(bool value)
{
	for (int i = 0; i < 100 && linked != value; i++)
		sleep_ms(10);
	return linked == value;
}

bool usbd_open(void)
{
	static const struct {
		uint32_t ordinal;
		void *place;
	} CALLS[] = {
		{ ORDINAL_INITIALIZE_DPC, &initialize_dpc },
		{ ORDINAL_INSERT_QUEUE_DPC, &insert_dpc },
		{ 740, &usbd.add_complete },
		{ 744, &usbd.endpoint_descriptor },
		{ 746, &usbd.open_default },
		{ 747, &usbd.open },
		{ 748, &usbd.queue },
		{ 749, &usbd.close_default },
		{ 750, &usbd.close },
		{ 751, &usbd.remove_complete },
		{ 758, &usbd.reset },
		{ 759, &usbd.device_descriptor },
	};
	for (uint32_t i = 0; i < sizeof CALLS / sizeof *CALLS; i++) {
		if (!(*(void **)CALLS[i].place = find_export("xboxkrnl.exe", CALLS[i].ordinal)))
			return false;
	}
	*(const void **)&usbd.interface_descriptor = INTERFACE_DESCRIPTOR;
	// The code that walks the list, the wireless receiver's entry in it, Usbd's own DPC and the call that has no number.
	if (*(const uint32_t *)0x800D6184 != 0x3D60801B || *(const uint32_t *)0x800D618C != 0x3BCB8048 || (uint32_t)WIRELESS_DRIVER->add != 0x800F3400
		|| *(const volatile uint16_t *)USBD_DPC != 0x0013 || INTERFACE_DESCRIPTOR[0] >> 16 != 0x8943 || INTERFACE_DESCRIPTOR[1] >> 16 != 0x3D60
		|| INTERFACE_DESCRIPTOR[2] >> 16 != 0x396B)
		return false;
	*(void **)&reset_unrecognized = find_export("xboxkrnl.exe", ORDINAL_RESET_UNRECOGNIZED);
	*(void **)&executable_module = find_export("xboxkrnl.exe", ORDINAL_EXECUTABLE_MODULE);
	const uint32_t *const reset_code = (const uint32_t *)RESET_UNRECOGNIZED_AT;
	if ((uint32_t)reset_unrecognized != RESET_UNRECOGNIZED_AT || reset_code[0] != 0x7D8802A6 || reset_code[1] != 0x4803300D)
		reset_unrecognized = NULL;
	entry.flags = WIRELESS_DRIVER->flags;
	entry.add = usb_add;
	entry.remove = usb_remove;
	entry.match = match;
	prepare(&link_dpc, link_entry);
	prepare(&unlink_dpc, unlink_entry);
	prepare(&give_back_dpc, give_back);
	prepare(&send_dpc, send_waiting);
	prepare(&offer_dpc, offer_again);
	(void)insert_dpc(&link_dpc, NULL, NULL);
	return wait_until_linked_is(true);
}

void usbd_offer_again(void) { offer_wanted = true; }

void usbd_tick(void)
{
	static HANDLE title;
	static uint32_t settled;
	const volatile int32_t *const done = (const volatile int32_t *)(offer_context + EVENT_AT + 4);
	uint32_t parked = 0;
	for (int i = 0; i < PARKED_COUNT; i++)
		parked += PARKED[i * 2] != 0;
	driver_link.parked = parked;

	if (offering) {
		if (*done) {
			offering = false;
			driver_link.busy = 0;
		}
		return;
	}
	// A change of titles resets those ports itself, and both at once can hang the console.
	const HANDLE now = executable_module ? *executable_module : 0;
	settled = now == title ? settled + 1 : 0;
	title = now;
	if (!offer_wanted || !reset_unrecognized || !executable_module || settled < TITLE_SETTLED_SECONDS)
		return;
	driver_link.busy = 1;
	__sync_synchronize();
	if (driver_link.hold) {
		driver_link.busy = 0;
		return;
	}
	offer_wanted = false;
	if (!parked) {
		driver_link.busy = 0;
		return;
	}
	for (uint32_t i = 0; i < sizeof offer_context; i++)
		offer_context[i] = 0;
	// An event no one waits on: its list points to itself.
	uint32_t *const event = (uint32_t *)(offer_context + EVENT_AT);
	event[2] = event[3] = (uint32_t)&event[2];
	offering = true;
	driver_link.offers++;
	(void)insert_dpc(&offer_dpc, NULL, NULL);
}

bool usbd_close(void)
{
	// What it's doing needs offer_context.
	for (int i = 0; i < OFFER_LIMIT_SECONDS && offering; i++) {
		sleep_ms(1000);
		usbd_tick();
	}
	if (offering)
		return false;
	if (linked)
		(void)insert_dpc(&unlink_dpc, NULL, NULL);
	if (!wait_until_linked_is(false))
		return false;
	// The console asks for each to be let go of, and then offers it to the others.
	(void)insert_dpc(&give_back_dpc, NULL, NULL);
	for (int i = 0; i < 300 && !usb_is_free(); i++)
		sleep_ms(10);
	return usb_is_free();
}
