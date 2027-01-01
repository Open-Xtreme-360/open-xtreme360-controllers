// SPDX-License-Identifier: GPL-3.0-or-later
// A resident plug-in of Xtreme360: it stays loaded while games run and makes other makers' USB controllers work as an
// Xbox 360's. The launcher loads it, and takes it out through driver_link.
#include "driver.h"

enum {
	KERNEL_BUILD = 17559,
	ORDINAL_CURRENT_TITLE = 0x1CF, // XamGetCurrentTitleId
	PRIORITY = 9,
	PATH_BYTES = 256,
};

DriverLink driver_link __attribute__((aligned(16), section(".data"))) = {
	.magic = { 'x', 't', 'r', 'e', 'm', 'e', '3', '6', '0', ' ', 'p', 'l', 'u', 'g', 'i', 'n' },
	.format = RESIDENT_FORMAT,
	.state = RESIDENT_STARTING,
	.version = DRIVER_VERSION,
};

void *find_export(const char *module, uint32_t ordinal)
{
	HANDLE handle = 0;
	void *address = NULL;
	if (XexGetModuleHandle(module, &handle) != 0 || !NT_SUCCESS(XexGetProcedureAddress(handle, ordinal, &address)))
		return NULL;
	return address;
}

void sleep_ms(uint32_t milliseconds)
{
	const int64_t interval = -(int64_t)milliseconds * 10000;
	KeDelayExecutionThread(0, 0, &interval);
}

// So that a game that's always busy doesn't hold a new controller or its rumble back.
static void raise_priority(void)
{
	enum { CURRENT_THREAD = 0x100, PRIORITY_BASE = 0xC9 };
	const uint8_t *processor;
	__asm__ volatile("mr %0, 13" : "=r"(processor));
	uint8_t *const thread = *(uint8_t *const *)(const void *)(processor + CURRENT_THREAD);
	(void)KeSetBasePriorityThread(thread, PRIORITY - thread[PRIORITY_BASE]);
}

// The profiles the mapper saved, from the folder this was loaded from.
static void read_profiles(HANDLE module)
{
	static const char NAME[] = "user-profiles.bin";
	static uint8_t file[PROFILE_FILE_HEADER + PROFILES_MAX * sizeof(Profile)] __attribute__((aligned(16)));
	const LDR_DATA_TABLE_ENTRY *const self = (const LDR_DATA_TABLE_ENTRY *)module;
	const uint32_t length = (self->full_dll_name[0] >> 16) / 2;
	const uint16_t *const wide = (const uint16_t *)self->full_dll_name[1];
	char path[PATH_BYTES];
	uint32_t folder = 0;
	if (!wide || length + sizeof NAME > PATH_BYTES)
		return;
	for (uint32_t i = 0; i < length; i++) {
		path[i] = (char)wide[i];
		if (path[i] == '\\')
			folder = i + 1;
	}
	for (uint32_t i = 0; i < sizeof NAME; i++)
		path[folder + i] = NAME[i];
	const ANSI_STRING name = { .length = (uint16_t)(folder + sizeof NAME - 1), .maximum_length = (uint16_t)(folder + sizeof NAME), .pointer = path };
	const OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io_status = { 0 };
	HANDLE handle;
	if (!NT_SUCCESS(NtCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &attributes, &io_status, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
		    FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE)))
		return;
	const uint64_t start = 0;
	const NTSTATUS status = NtReadFile(handle, 0, NULL, NULL, &io_status, file, sizeof file, &start);
	(void)NtClose(handle);
	const int count = NT_SUCCESS(status) ? profile_file_count(file, io_status.information) : -1;
	if (count <= 0)
		return;
	for (uint32_t i = 0; i < (uint32_t)count * sizeof(Profile); i++)
		((uint8_t *)driver_link.profiles)[i] = file[PROFILE_FILE_HEADER + i];
	driver_link.profile_count = (uint32_t)count;
	driver_link.profile_changes++;
}

static uint32_t start(HANDLE module)
{
	if (XboxKrnlVersion->build != KERNEL_BUILD)
		return REFUSED_KERNEL;
	read_profiles(module);
	if (!xinput_open())
		return REFUSED_INPUT;
	if (!usbd_open()) {
		xinput_close();
		return REFUSED_USB;
	}
	driver_link.unlocked = unlock_on();
	// What was plugged in before this was loaded.
	if (driver_link.unlocked)
		usbd_restart_refused();
	usbd_offer_again();
	return 0;
}

void plugin_main(HANDLE module)
{
	raise_priority();
	driver_link.refused = start(module);
	const bool works = !driver_link.refused;
	__sync_synchronize();
	driver_link.state = works ? RESIDENT_READY : RESIDENT_UNSUPPORTED;
	uint32_t (*const current_title)(void) = (uint32_t(*)(void))find_export("xam.xex", ORDINAL_CURRENT_TITLE);
	for (uint32_t ms = 0; !driver_link.quit; ms += TICK_MS) {
		if (works)
			xinput_tick();
		if (ms >= 1000) {
			ms = 0;
			if (current_title)
				usb_title = current_title();
			if (works)
				usbd_tick();
			driver_link.beats++;
		}
		sleep_ms(TICK_MS);
	}
	if (works) {
		if (driver_link.unlocked)
			unlock_off();
		while (!usbd_close())
			sleep_ms(1000);
		xinput_close();
		driver_link.state = RESIDENT_GONE;
	}
	sleep_ms(500); // the launcher still reads this
}
