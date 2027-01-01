// SPDX-License-Identifier: GPL-3.0-or-later
// Origin: https://github.com/InvoxiPlayGames/UsbdSecPatch (MIT)
// Lets wired controllers that speak the Xbox 360's protocol work without the authentication only the originals pass.
// The two places it changes are those of InvoxiPlayGames' UsbdSecPatch (MIT), for kernel 17559:
// - UsbdIsDeviceAuthenticated always says yes;
// - WgcAddDevice, the wired controller's driver, no longer gives up on one without a certain endpoint.
#include "driver.h"

enum { ORDINAL_IS_DEVICE_AUTHENTICATED = 745 };

#define WGC_ENDPOINT_CHECK ((uint32_t *)0x800F98E0)
#define BNE_CR6_16 0x409A0010u // skips 16 bytes ahead if the endpoint is there
#define B_16 0x48000010u       // always does
// UsbdIsDeviceAuthenticated as it comes. Until its second word is changed back too, it would answer with the device it was
// asked about, which is never zero.
#define AUTHENTICATED_0 0x7D8802A6u // mflr r12
#define AUTHENTICATED_1 0x9181FFF8u // stw r12, -8(r1)
#define LI_R3_1 0x38600001u
#define BLR 0x4E800020u

static uint32_t *authenticated;
static bool changed_check, changed_authenticated;

bool unlock_on(void)
{
	authenticated = find_export("xboxkrnl.exe", ORDINAL_IS_DEVICE_AUTHENTICATED);
	if (!authenticated)
		return false;
	const uint32_t check = *WGC_ENDPOINT_CHECK, first = authenticated[0], second = authenticated[1];
	// Already changed is fine too, as by UsbdSecPatch or the console's own image: then it isn't ours to put back.
	const bool original = first == AUTHENTICATED_0 && second == AUTHENTICATED_1, open = first == LI_R3_1 && second == BLR;
	if ((check != BNE_CR6_16 && check != B_16) || (!original && !open))
		return false;
	changed_check = check == BNE_CR6_16;
	if (changed_check)
		write_code(WGC_ENDPOINT_CHECK, B_16);
	changed_authenticated = original;
	if (changed_authenticated) {
		// The return goes first: a call in between gets the device it asked about, which means yes as well.
		write_code(&authenticated[1], BLR);
		write_code(&authenticated[0], LI_R3_1);
	}
	return true;
}

void unlock_off(void)
{
	if (changed_authenticated) {
		write_code(&authenticated[0], AUTHENTICATED_0);
		write_code(&authenticated[1], AUTHENTICATED_1);
	}
	if (changed_check)
		write_code(WGC_ENDPOINT_CHECK, BNE_CR6_16);
	changed_authenticated = changed_check = false;
}
