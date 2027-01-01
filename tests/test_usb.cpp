// SPDX-License-Identifier: GPL-3.0-or-later
// The driver's USB side against a Usbd that notes every mistake: a transfer queued twice, an endpoint used after it was
// closed, or a device that's touched once it's gone.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <vector>

extern "C" {
#include "usb.h"
DriverLink driver_link;
}

namespace {

int failures = 0;

#define CHECK(condition) \
	do { \
		if (!(condition) && failures++ < 20) \
			printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
	} while (0)

using Bytes = std::vector<uint8_t>;

struct Queued {
	UsbTransfer *transfer;
	uint32_t endpoint;
	bool closing;
};

struct Device {
	Bytes description, interface, report_descriptor;
	bool has_output = true;
	std::map<uint32_t, int> endpoints; // open ones: 0 control, 1 in, 2 out
	std::deque<Queued> queue;
	std::vector<Bytes> sent;
	std::vector<Bytes> asked;
	bool gone = false, removed = false;
	int resets = 0;
};

constexpr int32_t GONE = static_cast<int32_t>(0xC000009D);
bool close_at_once = false; // Usbd may end a close within the call
uint32_t last_endpoint = 0;
const Bytes INPUT = { 7, 5, 0x81, 3, 64, 0, 4 }, OUTPUT = { 7, 5, 0x02, 3, 64, 0, 4 };

Device &of(void *node) { return *static_cast<Device *>(node); }

int32_t open_as(void *node, int which, UsbTransfer *transfer)
{
	CHECK(!of(node).removed);
	transfer->endpoint = ++last_endpoint;
	of(node).endpoints[last_endpoint] = which;
	return 0;
}

void close_it(void *node, void *block)
{
	Device &device = of(node);
	auto *const transfer = static_cast<UsbTransfer *>(block);
	CHECK(device.endpoints.contains(transfer->saved_endpoint));
	// What was queued there ends first.
	const auto queue = device.queue;
	std::erase_if(device.queue, [&](const Queued &one) { return one.endpoint == transfer->saved_endpoint; });
	for (const Queued &one : queue) {
		if (one.endpoint == transfer->saved_endpoint)
			one.transfer->done(one.transfer, GONE);
	}
	device.endpoints.erase(transfer->saved_endpoint);
	if (close_at_once)
		transfer->done(transfer, 0);
	else
		device.queue.push_back({ transfer, 0, true });
}

// Ends the oldest transfer on this endpoint. False if there's none.
bool complete(Device &device, int which, int32_t status, const Bytes &data = {})
{
	for (auto it = device.queue.begin(); it != device.queue.end(); ++it) {
		if (it->closing || device.endpoints[it->endpoint] != which)
			continue;
		UsbTransfer *const transfer = it->transfer;
		device.queue.erase(it);
		if (!data.empty() && transfer->buffer)
			memcpy(transfer->buffer, data.data(), std::min<size_t>(data.size(), transfer->length));
		transfer->done(transfer, status);
		return true;
	}
	return false;
}

void finish_closing(Device &device)
{
	while (true) {
		const auto it = std::find_if(device.queue.begin(), device.queue.end(), [](const Queued &one) { return one.closing; });
		if (it == device.queue.end())
			return;
		UsbTransfer *const transfer = it->transfer;
		device.queue.erase(it);
		transfer->done(transfer, 0);
	}
}

void unplug(Device &device)
{
	device.gone = true;
	usb_remove(&device);
	finish_closing(device);
	CHECK(device.removed && device.queue.empty() && device.endpoints.empty());
}

std::unique_ptr<Device> make_hid(uint32_t model, const Bytes &report_descriptor)
{
	auto device = std::make_unique<Device>();
	device->description = { 18, 1, 0, 2, 0, 0, 0, 64, static_cast<uint8_t>(model >> 16), static_cast<uint8_t>(model >> 24), static_cast<uint8_t>(model),
		static_cast<uint8_t>(model >> 8), 0, 1, 0, 0, 0, 1 };
	device->interface = { 9, 4, 3, 0, 2, 3, 0, 0, 0, 9, 0x21, 0x11, 1, 0, 1, 0x22, 0, 0 };
	device->interface[16] = static_cast<uint8_t>(report_descriptor.size());
	device->interface[17] = static_cast<uint8_t>(report_descriptor.size() >> 8);
	// The length is at 7 from its start.
	device->report_descriptor = report_descriptor;
	return device;
}

std::unique_ptr<Device> make_xbox(uint32_t model)
{
	auto device = make_hid(model, {});
	device->interface = { 9, 4, 0, 0, 2, 0xFF, 0x47, 0xD0, 0, 7, 5, 0x02, 3, 64, 0, 4, 0, 0 };
	return device;
}

const Bytes GENERIC = { 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x04, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35,
	0x81, 0x02, 0x25, 0x07, 0x75, 0x04, 0x95, 0x01, 0x09, 0x39, 0x81, 0x42, 0x05, 0x09, 0x19, 0x01, 0x29, 0x0C, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0C, 0x81, 0x02, 0xC0 };

const PadState &state_of(int place) { return pads_seen[place].states[pads_seen[place].newest]; }

bool plug(Device &device)
{
	if (!usb_match(device.interface.data(), device.description.data()))
		return false;
	usb_add(&device);
	return true;
}

void start_hid(Device &device)
{
	CHECK(plug(device) && complete(device, 0, 0) && complete(device, 0, 0, device.report_descriptor));
}

void test_generic()
{
	const auto device = make_hid(0x12345678, GENERIC);
	start_hid(*device);
	CHECK(device->asked.size() == 2 && device->asked[0] == (Bytes{ 0, 9, 1, 0, 0, 0, 0, 0 }) && device->asked[1] == (Bytes{ 0x81, 6, 0, 0x22, 3, 0, static_cast<uint8_t>(GENERIC.size()), 0 }));
	CHECK(driver_link.pads[0].kind == PAD_HID && driver_link.pads[0].model == 0x12345678 && !pads_seen[0].present);
	CHECK(complete(*device, 1, 0, { 0x80, 0x80, 0x80, 0x80, 0x0F, 0 }) && pads_seen[0].present && !state_of(0).buttons);
	CHECK(complete(*device, 1, 0, { 0x80, 0x80, 0x80, 0x80, 0x00, 0 }) && state_of(0).buttons == 1 && driver_link.pads[0].reports == 2);
	// A report that failed changes nothing and the next is asked for.
	CHECK(complete(*device, 1, GONE) && state_of(0).buttons == 1 && complete(*device, 1, 0, { 0x80, 0x80, 0x80, 0x80, 0x04, 0 }) && state_of(0).buttons == 2);
	// What's held, for the mapper, only while it's quiet.
	const auto moved = [&](const Bytes &report) { return complete(*device, 1, 0, report) ? driver_link.pads[0].moved : ~0u; };
	CHECK(moved({ 0x80, 0x80, 0x80, 0x80, 0x1F, 0 }) == 0);
	driver_link.quiet = 1;
	CHECK(moved({ 0x80, 0x80, 0x80, 0, 0x0F, 0 }) == 0);
	CHECK(moved({ 0x80, 0x80, 0x80, 0, 0x2F, 0 }) == (FROM_BUTTON << 24 | 1 << 16) && moved({ 0x80, 0x80, 0x80, 0, 0x02, 0 }) == (FROM_HAT << 24 | 2 << 16));
	CHECK(moved({ 0x80, 0x10, 0x90, 0, 0x0F, 0 }) == (FROM_AXIS_LOWER << 8 | 1) && moved({ 0xF0, 0x80, 0x80, 0, 0x0F, 0 }) == FROM_AXIS_UPPER << 8);
	CHECK(moved({ 0x80, 0x80, 0x80, 0xFF, 0x4F, 0 }) == (FROM_BUTTON << 24 | 2 << 16 | FROM_AXIS << 8 | 3));
	driver_link.quiet = 0;
	CHECK(moved({ 0x80, 0x80, 0x80, 0x80, 0x1F, 0 }) == 0 && driver_link.pads[0].profile.from[PAD_LX][0] == FROM_AXIS);
	// Its own profile takes over at once.
	Profile &own = driver_link.profiles[0];
	const HidLayout none = {};
	(void)profile_known(0x12345678, &none, &own);
	own.from[PAD_UP][1] = 4, own.from[PAD_DOWN][1] = 1;
	driver_link.profile_count = 1;
	driver_link.profile_changes = driver_link.profile_changes + 1;
	CHECK(complete(*device, 1, 0, { 0x80, 0x80, 0x80, 0x80, 0x04, 0 }) && state_of(0).buttons == 1);
	driver_link.profile_count = 0;
	driver_link.profile_changes = driver_link.profile_changes + 1;
	unplug(*device);
	CHECK(!pads_seen[0].present && usb_is_free() && driver_link.pads[0].kind == PAD_NONE);
}

void test_xbox()
{
	const auto device = make_xbox(0x045E0B12);
	CHECK(plug(*device) && complete(*device, 0, 0) && complete(*device, 0, GONE)); // without a headset, it's an error
	CHECK(device->asked.size() == 2 && device->asked[1] == (Bytes{ 1, 11, 0, 0, 1, 0, 0, 0 }) && device->sent.size() == 1 && device->sent[0][0] == 5);
	CHECK(complete(*device, 2, 0) && device->sent.size() == 2 && device->sent[1][0] == 10 && complete(*device, 2, 0) && device->sent.size() == 2);
	// It starts over when the controller says hello, and what it wants an answer to gets one.
	CHECK(complete(*device, 1, 0, Bytes{ 2, 0x20, 1, 4, 0, 0, 0, 0 }) && device->sent.size() == 3 && device->sent[2][0] == 5);
	CHECK(complete(*device, 2, 0) && complete(*device, 2, 0) && !pads_seen[0].present);
	CHECK(complete(*device, 1, 0, Bytes{ 7, 0x30, 9, 2, 1, 0x5B }) && state_of(0).guide && device->sent.back()[0] == 1 && device->sent.back()[2] == 9 && complete(*device, 2, 0));
	CHECK(complete(*device, 1, 0, Bytes{ 0x20, 0, 5, 14, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) && state_of(0).buttons == 0x1000 && state_of(0).guide);
	pads_seen[0].rumble[0] = 100;
	pads_seen[0].rumble_waits = true;
	usb_send_waiting();
	CHECK(device->sent.back()[0] == 9 && device->sent.back()[8] == 100 && complete(*device, 2, 0));
	const auto headset = make_xbox(0x045E0B12);
	headset->interface[2] = 1;
	CHECK(!plug(*headset));
	unplug(*device);
}

void test_others()
{
	const auto keyboard = make_hid(0x11112222, GENERIC);
	keyboard->interface[6] = keyboard->interface[7] = 1;
	CHECK(!plug(*keyboard));
	// DualShock 3 is asked to start, and Switch Pro greeted twice.
	const auto dualshock = make_hid(0x054C0268, GENERIC), pro = make_hid(0x057E2009, GENERIC);
	start_hid(*dualshock);
	start_hid(*pro);
	CHECK(dualshock->asked.size() == 3 && dualshock->asked[2] == (Bytes{ 0x21, 9, 0xF4, 3, 3, 0, 4, 0 }) && complete(*dualshock, 0, 0));
	CHECK(pro->sent.size() == 1 && complete(*pro, 2, 0) && pro->sent.size() == 2 && pro->sent[1] == (Bytes{ 0x80, 4 }) && complete(*pro, 2, 0));
	// There's room for four; the fifth is refused until one is gone, and the console was told.
	const auto third = make_hid(1, GENERIC), fourth = make_hid(2, GENERIC), fifth = make_hid(3, GENERIC);
	CHECK(plug(*third) && plug(*fourth) && !plug(*fifth));
	pads_seen[2].bound = true;
	unplug(*third);
	CHECK(!plug(*fifth));
	pads_seen[2].bound = false;
	CHECK(plug(*fifth));
	usb_give_back();
	CHECK(dualshock->resets == 1 && !third->resets && fifth->resets == 1);
	unplug(*pro);
	unplug(*dualshock);
	unplug(*fourth);
	unplug(*fifth);
	CHECK(usb_is_free());
	// One that says it has no descriptor, or too long a one, is kept but not used.
	const auto strange = make_hid(4, {});
	CHECK(plug(*strange) && strange->asked.empty());
	unplug(*strange);
}

// Anything in any order, unplugging at every moment.
void test_anything()
{
	std::mt19937 random(11);
	const auto pick = [&](unsigned most) { return static_cast<unsigned>(random() % most); };
	constexpr uint32_t MODELS[] = { 0x054C0268, 0x057E2009, 0x054C09CC, 0x054C0CE6, 0x12345678 };
	std::vector<std::unique_ptr<Device>> devices;
	for (int i = 0; i < 300000; i++) {
		close_at_once = pick(2);
		if (devices.size() < 6 && pick(8) == 0) {
			auto device = pick(3) ? make_hid(MODELS[pick(5)], GENERIC) : make_xbox(pick(2) ? 0x045E02EA : 0x0E6F0001);
			device->has_output = pick(4) != 0;
			if (plug(*device))
				devices.push_back(std::move(device));
			continue;
		}
		if (devices.empty())
			continue;
		const size_t at = pick(static_cast<unsigned>(devices.size()));
		Device &device = *devices[at];
		if (pick(40) == 0) {
			unplug(device);
			devices.erase(devices.begin() + static_cast<std::ptrdiff_t>(at));
			continue;
		}
		Bytes data(64);
		for (uint8_t &byte : data)
			byte = static_cast<uint8_t>(random());
		const int which = static_cast<int>(pick(3));
		if (which == 0 && pick(8))
			data = device.report_descriptor;
		if (which == 1 && pick(2))
			data[0] = pick(2) ? 0x20 : 0x02, data[1] &= 0x3F, data[3] = 14;
		(void)complete(device, which, pick(10) ? 0 : GONE, data);
		if (pick(5) == 0) {
			pads_seen[pick(4)].rumble_waits = true;
			usb_send_waiting();
		}
	}
	for (const auto &device : devices)
		unplug(*device);
	CHECK(usb_is_free());
}

} // namespace

Usbd usbd = { // extern "C" by usb.h
	.device_descriptor = [](void *node) -> const uint8_t * { return of(node).description.data(); },
	.interface_descriptor = [](void *node) -> const uint8_t * { return of(node).interface.data(); },
	.endpoint_descriptor = [](void *node, int index, int type, int direction) -> const uint8_t * {
		CHECK(!index && type == 3);
		return direction ? INPUT.data() : of(node).has_output ? OUTPUT.data() : nullptr;
	},
	.add_complete = [](void *, int32_t) {},
	.open_default = [](void *node, UsbControl *transfer) { return open_as(node, 0, &transfer->base); },
	.open = [](void *node, int, int address, int bytes, int, UsbTransfer *transfer) {
		CHECK(bytes == 64);
		return open_as(node, address & 0x80 ? 1 : 2, transfer);
	},
	.queue = [](void *node, void *block) {
		Device &device = of(node);
		auto *const transfer = static_cast<UsbTransfer *>(block);
		CHECK(!device.gone && !device.removed && device.endpoints.contains(transfer->endpoint) && transfer->saved_endpoint == transfer->endpoint);
		for (const Queued &one : device.queue)
			CHECK(one.transfer != transfer);
		const int which = device.endpoints[transfer->endpoint];
		if (which == 0) {
			const auto *const control = static_cast<const UsbControl *>(block);
			device.asked.push_back(Bytes(&control->request_type, &control->request_type + 8));
		} else if (which == 2) {
			const auto *const data = static_cast<const uint8_t *>(transfer->buffer);
			device.sent.push_back(Bytes(data, data + transfer->length));
		}
		device.queue.push_back({ transfer, transfer->endpoint, false });
	},
	.close_default = close_it,
	.close = close_it,
	.remove_complete = [](void *node) {
		CHECK(!of(node).removed && of(node).endpoints.empty());
		of(node).removed = true;
	},
	.reset = [](void *node, uint32_t) { of(node).resets++; },
};

void test_refused()
{
	// A root with a hub, a taken device, one turned down, one with two interfaces and one that has lost its own.
	const UsbNode nodes[] = {
		{ 0, 0, 0, {}, 4, 0, NO_NODE, 1, NO_NODE },
		{ 0, 1, 0, {}, 4, 0, 0, 2, 5 },
		{ 0, 1, 0, {}, 2, 0, 1, NO_NODE, 3 },
		{ 0, 0, 4, {}, 2, 0, 1, NO_NODE, 4 },
		{ 0, 0, 0x88, {}, 2, 0, 1, NO_NODE, NO_NODE },
		{ 0, 0, 4, {}, 3, 0, 0, 6, 8 },
		{ 0, 1, 4, {}, 5, 0, 5, NO_NODE, 7 },
		{ 0, 0, 4, {}, 5, 0, 5, NO_NODE, NO_NODE },
		{ 0, 0, 8, {}, 3, 0, 0, NO_NODE, NO_NODE },
	};
	const UsbNode *found[4] = {};
	CHECK(usb_refused(nodes, nodes, found, 4) == 2 && found[0] == &nodes[3] && found[1] == &nodes[8]);
	CHECK(usb_refused(nodes, nodes, found, 1) == 1);
	// One that goes round in circles ends too.
	const UsbNode circle[] = { { 0, 0, 0, {}, 4, 0, NO_NODE, 1, NO_NODE }, { 0, 1, 0, {}, 2, 0, 0, NO_NODE, 1 } };
	CHECK(usb_refused(circle, circle, found, 4) == 0);
}

int main()
{
	test_refused();
	for (const bool at_once : { false, true }) {
		close_at_once = at_once;
		test_generic();
		test_xbox();
		test_others();
	}
	test_anything();
	printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
	return failures ? 1 : 0;
}
