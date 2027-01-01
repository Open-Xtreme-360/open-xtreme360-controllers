// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <random>
#include <vector>

#include "pad/gip.h"
#include "pad/profile.h"

namespace {

int failures = 0;

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
			failures++; \
		} \
	} while (0)

using Bytes = std::vector<uint8_t>;

// DualShock 4's, up to the end of its buttons and triggers.
const Bytes DUALSHOCK_4 = { 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35, 0x15, 0x00, 0x26, 0xFF, 0x00,
	0x75, 0x08, 0x95, 0x04, 0x81, 0x02, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3B, 0x01, 0x65, 0x14, 0x75, 0x04, 0x95, 0x01, 0x81, 0x42,
	0x65, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x0E, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0E, 0x81, 0x02, 0x06, 0x00, 0xFF, 0x09, 0x20, 0x75, 0x06,
	0x95, 0x01, 0x15, 0x00, 0x25, 0x7F, 0x81, 0x02, 0x05, 0x01, 0x09, 0x33, 0x09, 0x34, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x02, 0x81, 0x02, 0xC0 };

// The cheap ones with no name: no report ids, a maximum of 255 in one byte, and padding.
const Bytes GENERIC = { 0x05, 0x01, 0x09, 0x04, 0xA1, 0x01, 0xA1, 0x02, 0x75, 0x08, 0x95, 0x05, 0x15, 0x00, 0x25, 0xFF, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32,
	0x09, 0x35, 0x09, 0x36, 0x81, 0x02, 0x75, 0x04, 0x95, 0x01, 0x25, 0x07, 0x09, 0x39, 0x81, 0x42, 0x75, 0x01, 0x95, 0x0C, 0x25, 0x01, 0x05, 0x09, 0x19,
	0x01, 0x29, 0x0C, 0x81, 0x02, 0xC0, 0xC0 };

const Bytes KEYBOARD = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xC0 };

bool parse(const Bytes &descriptor, HidLayout &layout) { return hid_parse(descriptor.data(), static_cast<uint32_t>(descriptor.size()), &layout); }

// The middle of a byte isn't quite the middle.
bool centered(int value) { return std::abs(value) < 200; }

PadState apply(const Profile &profile, const HidLayout &layout, const Bytes &report)
{
	PadState state = {};
	CHECK(profile_apply(&profile, &layout, report.data(), static_cast<uint32_t>(report.size()), &state));
	return state;
}

void test_dualshock_4()
{
	HidLayout layout;
	CHECK(parse(DUALSHOCK_4, layout));
	CHECK(layout.has_ids && layout.axis_count == 6 && layout.hat.bit == 32 && layout.buttons[0].bit == 36 && layout.buttons[13].bit == 49 && !layout.buttons[14].size);
	Profile profile;
	CHECK(profile_known(0x054C09CC, &layout, &profile) && !profile.flags);
	PadState state = apply(profile, layout, { 1, 0x80, 0x80, 0x80, 0x80, 0x08, 0, 0, 0, 0 });
	CHECK(!state.buttons && !state.left_x && !state.left_y && !state.right_x && !state.right_y && !state.left_trigger && !state.guide);
	// Cross, up and right, left stick up and right stick to the right, L2 half way, and the PS button.
	state = apply(profile, layout, { 1, 0x80, 0x00, 0xFF, 0x80, 0x21, 0x10, 0x01, 0x80, 0xFF });
	CHECK(state.buttons == (0x1000 | 0x0001 | 0x0008 | 0x0020));
	CHECK(state.left_y == 32767 && centered(state.left_x) && state.right_x == 32767 && centered(state.right_y));
	CHECK(state.left_trigger == 0x80 && state.right_trigger == 0xFF && state.guide);
	PadState same = state;
	const Bytes other = { 5, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, cut = { 1, 0 };
	CHECK(!profile_apply(&profile, &layout, other.data(), 10, &same) && !profile_apply(&profile, &layout, cut.data(), 2, &same));
	CHECK(!memcmp(&same, &state, sizeof same));
}

void test_generic()
{
	HidLayout layout;
	CHECK(parse(GENERIC, layout) && !layout.has_ids && layout.axis_count == 5 && layout.axes[0].high == 255 && layout.hat.bit == 40);
	Profile profile;
	CHECK(!profile_known(0x12345678, &layout, &profile) && profile.flags == PROFILE_GUESSED && profile.model[0] == 0x12 && profile.model[3] == 0x78);
	PadState state = apply(profile, layout, { 0x80, 0x80, 0x80, 0x80, 0, 0x0F, 0 });
	CHECK(!state.buttons && !state.left_x && !state.right_y);
	state = apply(profile, layout, { 0, 0xFF, 0x80, 0x80, 0, 0x04, 0 });
	CHECK(state.left_x < -23000 && state.left_y < -23000 && state.buttons == 0x0002);
	HidLayout keyboard;
	CHECK(!parse(KEYBOARD, keyboard));
}

void test_special()
{
	HidLayout layout;
	Profile profile;
	CHECK(pad_special_layout(0x054C0268, &layout) && profile_known(0x054C0268, &layout, &profile));
	Bytes report(49);
	report[0] = 1, report[2] = 0x18, report[3] = 0x40, report[6] = 0xFF, report[7] = report[8] = report[9] = 0x80, report[18] = 0xFF;
	PadState state = apply(profile, layout, report);
	CHECK(state.buttons == (0x0010 | 0x0001 | 0x1000) && state.left_x == 32767 && state.left_trigger == 0xFF && !state.right_trigger);
	CHECK(pad_special_layout(0x057E2009, &layout) && profile_known(0x057E2009, &layout, &profile));
	report.assign(64, 0);
	report[0] = 0x30, report[3] = 0x04 | 0x80, report[4] = 0x02, report[5] = 0x02;
	const uint32_t left = 2000u | 3500u << 12, right = 2000u | 2000u << 12;
	for (int i = 0; i < 3; i++)
		report[6 + i] = static_cast<uint8_t>(left >> i * 8), report[9 + i] = static_cast<uint8_t>(right >> i * 8);
	state = apply(profile, layout, report);
	CHECK(state.buttons == (0x1000 | 0x0010 | 0x0001) && state.right_trigger == 0xFF && state.left_y == 32767 && centered(state.left_x) && !state.right_x);
	CHECK(!pad_special_layout(0x054C09CC, &layout));
}

void test_profiles()
{
	Profile list[3] = {};
	for (auto &[index, title] : { std::pair{ 0, 0 }, std::pair{ 1, 7 } })
		list[index].model[3] = 9, list[index].title[3] = static_cast<uint8_t>(title);
	list[2].model[3] = 8;
	CHECK(profile_find(list, 3, 9, 7) == &list[1] && profile_find(list, 3, 9, 5) == &list[0] && profile_find(list, 3, 8, 5) == &list[2]);
	CHECK(!profile_find(list, 3, 1, 0) && !profile_find(list, 0, 9, 0));
	Bytes file(PROFILE_FILE_HEADER + 2 * sizeof(Profile));
	memcpy(file.data(), PROFILE_FILE_MAGIC, PROFILE_FILE_HEADER);
	const auto length = static_cast<uint32_t>(file.size());
	CHECK(profile_file_count(file.data(), length) == 2 && profile_file_count(file.data(), length - 1) == -1 && profile_file_count(file.data(), 4) == -1);
	file[0] = 'Y';
	CHECK(profile_file_count(file.data(), length) == -1 && sizeof(Profile) == 56);

	// A stick never jumps, never turns back by more than the rounding, and gets to its end.
	Profile dead = {};
	dead.dead[0] = 40;
	int16_t last = 0;
	for (int x = 0; x <= 32767; x += 7) {
		PadState state = {};
		state.left_x = static_cast<int16_t>(x);
		state.left_y = state.right_x = static_cast<int16_t>(-x);
		pad_dead_zones(&dead, &state);
		CHECK(state.left_x >= last - 3 && state.left_x - last < 40 && state.left_y == -state.left_x && state.right_x == -x);
		last = state.left_x;
	}
	CHECK(last == 32767);
}

void test_gip()
{
	uint8_t packet[GIP_PACKET_MAX], reply[GIP_PACKET_MAX];
	uint32_t length;
	Bytes report(GIP_REPORT);
	HidLayout layout;
	Profile profile;
	gip_layout(&layout);
	profile_xbox(0x045E0B12, &profile);
	CHECK(gip_wake(0x045E02EA, 0, 1, packet) == 5 && packet[0] == 5 && packet[2] == 1);
	CHECK(gip_wake(0x045E02EA, 1, 2, packet) == 5 && packet[3] == 15 && gip_wake(0x045E02EA, 2, 3, packet) == 7 && !gip_wake(0x045E02EA, 3, 4, packet));
	CHECK(gip_wake(0x0E6F0139, 2, 3, packet) == 6 && packet[0] == 6 && !gip_wake(0x0E6F0139, 3, 3, packet));
	const Bytes hello = { 0x02, 0x20, 0x01, 0x1C, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	CHECK(gip_take(hello.data(), static_cast<uint32_t>(hello.size()), report.data(), reply, &length) == GIP_HELLO && !length);
	// A, up and the right bumper, half of LT, all of RT, and the left stick up.
	const Bytes input = { 0x20, 0x00, 0x05, 0x0E, 0x10, 0x21, 0x00, 0x02, 0xFF, 0x03, 0, 0, 0xFF, 0x7F, 0, 0x80, 0, 0 };
	CHECK(gip_take(input.data(), static_cast<uint32_t>(input.size()), report.data(), reply, &length) == GIP_STATE && !length);
	PadState state = apply(profile, layout, report);
	CHECK(state.buttons == (0x1000 | 0x0001 | 0x0200) && state.left_trigger == 128 && state.right_trigger == 255 && state.left_y == 32767 && state.right_x < -32760);
	const Bytes guide = { 0x07, 0x30, 0x09, 0x02, 0x01, 0x5B };
	CHECK(gip_take(guide.data(), 6, report.data(), reply, &length) == GIP_STATE);
	state = apply(profile, layout, report);
	CHECK(state.guide && state.buttons);
	const Bytes wanted = { 0x01, 0x20, 0x09, 0x09, 0x00, 0x07, 0x20, 0x02, 0, 0, 0, 0, 0 };
	CHECK(length == wanted.size() && !memcmp(reply, wanted.data(), length));
	CHECK(gip_take(input.data(), 10, report.data(), reply, &length) == GIP_OTHER);
	CHECK(gip_rumble(50, 100, 7, packet) == 13 && packet[2] == 7 && packet[8] == 50 && packet[9] == 100);
}

// Nothing that a broken or hostile device sends reads or writes where it shouldn't.
void test_anything()
{
	std::mt19937 random(7);
	for (int i = 0; i < 200000; i++) {
		Bytes descriptor = i % 3 ? i % 2 ? DUALSHOCK_4 : GENERIC : Bytes(random() % 80);
		for (unsigned long j = 0, count = random() % 6; j < count && !descriptor.empty(); j++)
			descriptor[random() % descriptor.size()] = static_cast<uint8_t>(random());
		if (i % 3 == 0)
			for (uint8_t &byte : descriptor)
				byte = static_cast<uint8_t>(random());
		descriptor.resize(descriptor.size() - (descriptor.empty() ? 0 : random() % descriptor.size() * (i % 5 == 0)));
		descriptor.shrink_to_fit();
		HidLayout layout;
		(void)parse(descriptor, layout);
		Profile profile;
		(void)profile_known(i % 2 ? 0x054C09CC : static_cast<uint32_t>(random()), &layout, &profile);
		if (i % 4 == 0)
			for (auto &from : profile.from)
				from[0] = static_cast<uint8_t>(random() % 9), from[1] = static_cast<uint8_t>(random());
		Bytes report(random() % 70);
		for (uint8_t &byte : report)
			byte = static_cast<uint8_t>(random());
		PadState state = {};
		(void)profile_apply(&profile, &layout, report.data(), static_cast<uint32_t>(report.size()), &state);
		uint8_t reply[GIP_PACKET_MAX];
		uint32_t length;
		uint8_t told[GIP_REPORT] = {};
		(void)gip_take(report.data(), static_cast<uint32_t>(report.size()), told, reply, &length);
		CHECK(length <= GIP_PACKET_MAX);
	}
}

} // namespace

int main()
{
	test_dualshock_4();
	test_generic();
	test_special();
	test_profiles();
	test_gip();
	test_anything();
	printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
	return failures ? 1 : 0;
}
