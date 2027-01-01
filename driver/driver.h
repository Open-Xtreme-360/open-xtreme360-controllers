// SPDX-License-Identifier: GPL-3.0-or-later
// What the driver's files share. It runs in the kernel's own process, with no C library, floating point or VMX.
#pragma once
#include "usb.h"
#include "xsdk/kernel.h"
#include "xsdk/plugin.h"

// Where it gives up, in DriverLink's refused.
enum { REFUSED_KERNEL = 1, REFUSED_USB, REFUSED_INPUT };

// xboxkrnl.exe's or xam.xex's; null if it has no such export.
void *find_export(const char *module, uint32_t ordinal);
void sleep_ms(uint32_t milliseconds);

// detour.c: writes one instruction and makes every processor see it.
void write_code(uint32_t *at, uint32_t instruction);
// Puts a function of ours in the place of another.
typedef struct {
	uint32_t *target;
	uint32_t original[4];
	bool placed;
} Detour;
// What calls the original from then on, or null if it can't be replaced. It changes nothing in the target.
void *detour_prepare(Detour *detour, uint32_t index, void *target);
void detour_place(Detour *detour, void *hook);
void detour_remove(Detour *detour);

// usbd.c: the kernel's side of usb.c. Opening fails, changing nothing, on code it doesn't know.
bool usbd_open(void);
void usbd_send_waiting(void);
void usbd_offer_again(void); // soon, what no driver took
void usbd_restart_refused(void); // what one turned down
void usbd_tick(void);        // once a second
// The driver must stay loaded if this fails.
bool usbd_close(void);

// unlock.c: lets in wired controllers in Xbox 360 mode that aren't the original's. It fails, changing nothing, on code it
// doesn't know.
bool unlock_on(void);
void unlock_off(void);

// xinput.c: shows the controllers to games and to the console.
bool xinput_open(void);
void xinput_tick(void); // at each of the main loop's turns
void xinput_close(void);
enum { TICK_MS = 16 };
