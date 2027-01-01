// SPDX-License-Identifier: GPL-3.0-or-later
// Origin: https://github.com/EinTim23/hiddriver360 (GPL-3.0)
// Origin: https://github.com/Jacckii/Xbox360-Series-Controllers-Native (GPL-3.0)
// The order of Usbd's calls is that of EinTim23's hiddriver360 and Jacckii's Xbox360-Series-Controllers-Native (GPL-3.0).
#include "usb.h"

#include "pad/gip.h"

enum {
	CLASS_HID = 3,
	INTERRUPT = 3,
	DIRECTION_OUT = 0,
	DIRECTION_IN = 1,
	HID_DESCRIPTOR = 0x21,
	CANCELLED = (int32_t)0xC0000120,
	ERRORS_IN_A_ROW = 100,
	DUALSHOCK_3 = 0x054C0268,
	DUALSHOCK_4 = 0x054C05C4,
	DUALSHOCK_4_SLIM = 0x054C09CC,
	DUALSENSE = 0x054C0CE6,
	SWITCH_PRO = 0x057E2009,
};

// What's asked of a controller, one thing after the other.
typedef enum { CONFIGURE, ASK, LEARN, OPEN, WORKING, FAILED } Stage;

typedef struct {
	void *volatile node;
	volatile bool leaving;
	uint8_t kind, interface, stage;
	uint32_t model;
	uint16_t descriptor_bytes;
	bool control_open, input_open, output_open;
	bool sending;
	uint8_t greeting; // the next of the packets that wake it up
	uint8_t sequence;
	uint8_t packet_bytes;
	uint8_t closing_step;
	uint32_t errors;
	uint32_t reply_bytes;
	uint32_t profile_changes, title; // those its profile was chosen with
	uint32_t rest[HID_AXES];         // where its axes were when it was made quiet
	HidLayout layout;
	Profile profile;
	UsbControl control;
	UsbTransfer input, output;
	UsbControl closing[3];
	uint8_t report[PAD_REPORT]; // an Xbox One controller's, put together
	uint8_t reply[GIP_PACKET_MAX];
} Pad;

static Pad pads[PADS];
PadSeen pads_seen[PADS];
volatile uint32_t usb_title;

// The USB controller reads and writes these itself, so each has its cache lines for itself.
static uint8_t descriptors[PADS][PAD_DESCRIPTOR] __attribute__((aligned(PAD_DESCRIPTOR)));
static uint8_t inputs[PADS][128] __attribute__((aligned(128)));
static uint8_t outputs[PADS][128] __attribute__((aligned(128)));

static uint32_t place_of(const Pad *pad) { return (uint32_t)(pad - pads); }

static void copy(uint8_t *to, const uint8_t *from, uint32_t bytes)
{
	for (uint32_t i = 0; i < bytes; i++)
		to[i] = from[i];
}

static void show_stage(Pad *pad, Stage stage)
{
	pad->stage = (uint8_t)stage;
	driver_link.pads[place_of(pad)].stage = stage;
}

static Pad *free_pad(void)
{
	for (uint32_t i = 0; i < PADS; i++) {
		if (!pads[i].node && !pads_seen[i].bound && !pads_seen[i].present)
			return &pads[i];
	}
	return NULL;
}

bool usb_is_free(void)
{
	for (uint32_t i = 0; i < PADS; i++) {
		if (pads[i].node)
			return false;
	}
	return true;
}

static uint32_t kind_of(const uint8_t *interface)
{
	const uint32_t type = (uint32_t)interface[5] << 16 | (uint32_t)interface[6] << 8 | interface[7];
	if (type == GIP_INTERFACE && interface[2] == 0) // the others are its headset's
		return PAD_XBOX;
	return type == (uint32_t)CLASS_HID << 16 ? PAD_HID : PAD_NONE; // not a keyboard or a mouse, which say so
}

uint32_t usb_match(const uint8_t *interface, const uint8_t *device)
{
	(void)device;
	return kind_of(interface) != PAD_NONE && free_pad() != NULL;
}

// Sending

static uint32_t greet(Pad *pad, uint8_t *packet)
{
	if (pad->kind == PAD_XBOX)
		return gip_wake(pad->model, pad->greeting, pad->sequence, packet);
	if (pad->model == SWITCH_PRO && pad->greeting < 2) {
		packet[0] = 0x80;
		packet[1] = pad->greeting ? 4 : 2; // a handshake, then to go on over USB
		return 2;
	}
	return 0;
}

static uint32_t rumble(const Pad *pad, uint8_t left, uint8_t right, uint8_t *packet)
{
	left = (uint8_t)((uint32_t)left * pad->profile.rumble / 100);
	right = (uint8_t)((uint32_t)right * pad->profile.rumble / 100);
	if (pad->kind == PAD_XBOX)
		return gip_rumble(left, right, pad->sequence, packet);
	// As Linux's hid-sony and hid-playstation do, without touching the lights.
	const bool dualsense = pad->model == DUALSENSE;
	if (!dualsense && pad->model != DUALSHOCK_4 && pad->model != DUALSHOCK_4_SLIM)
		return 0;
	const uint32_t bytes = dualsense ? 48 : 32, motors = dualsense ? 3 : 4;
	for (uint32_t i = 0; i < bytes; i++)
		packet[i] = 0;
	packet[0] = dualsense ? 2 : 5;
	packet[1] = dualsense ? 3 : 1;
	packet[motors] = (uint8_t)(right * 255u / 100);
	packet[motors + 1] = (uint8_t)(left * 255u / 100);
	return bytes;
}

static int32_t sent(UsbTransfer *transfer, int32_t status);

static void send_next(Pad *pad)
{
	if (!pad->output_open || pad->sending || pad->leaving)
		return;
	uint8_t *const packet = outputs[place_of(pad)];
	PadSeen *const seen = &pads_seen[place_of(pad)];
	uint32_t bytes = pad->reply_bytes;
	if (!pad->sequence)
		pad->sequence = 1;
	if (bytes) {
		copy(packet, pad->reply, bytes);
		pad->reply_bytes = 0;
	} else if ((bytes = greet(pad, packet)) != 0) {
		pad->greeting++;
		pad->sequence++;
	} else if (seen->rumble_waits) {
		seen->rumble_waits = false;
		bytes = rumble(pad, seen->rumble[0], seen->rumble[1], packet);
		pad->sequence++;
	}
	if (!bytes)
		return;
	pad->sending = true;
	pad->output.buffer = packet;
	pad->output.length = bytes;
	pad->output.flags = 1;
	pad->output.done = sent;
	pad->output.saved_endpoint = pad->output.endpoint;
	usbd.queue(pad->node, &pad->output);
}

static int32_t sent(UsbTransfer *transfer, int32_t status)
{
	Pad *const pad = (Pad *)(void *)((uint8_t *)transfer - offsetof(Pad, output));
	pad->sending = false;
	if (status >= 0)
		send_next(pad);
	return 0;
}

void usb_send_waiting(void)
{
	for (uint32_t i = 0; i < PADS; i++) {
		if (pads[i].node)
			send_next(&pads[i]);
	}
}

// Receiving

static void choose_profile(Pad *pad)
{
	const uint32_t changes = driver_link.profile_changes, title = usb_title;
	if (pad->profile_changes == changes && pad->title == title)
		return;
	pad->profile_changes = changes;
	pad->title = title;
	const uint32_t count = driver_link.profile_count;
	const Profile *const own = profile_find(driver_link.profiles, count < PROFILES_MAX ? count : PROFILES_MAX, pad->model, title);
	if (own)
		pad->profile = *own;
	else if (pad->kind == PAD_XBOX)
		profile_xbox(pad->model, &pad->profile);
	else
		(void)profile_known(pad->model, &pad->layout, &pad->profile);
	driver_link.pads[place_of(pad)].profile = pad->profile;
}

static void show_moved(Pad *pad, const uint8_t *data, uint32_t bytes)
{
	PadShown *const shown = &driver_link.pads[place_of(pad)];
	if (!(driver_link.quiet >> place_of(pad) & 1)) {
		for (int i = 0; i < HID_AXES; i++)
			pad->rest[i] = 0;
		shown->moved = 0;
		return;
	}
	PadMoved moved;
	if (pad_moved(&pad->layout, data, bytes, pad->rest, &moved))
		shown->moved = (uint32_t)moved.button[0] << 24 | (uint32_t)moved.button[1] << 16 | (uint32_t)moved.axis[0] << 8 | moved.axis[1];
}

static void take_report(Pad *pad, const uint8_t *data)
{
	PadShown *const shown = &driver_link.pads[place_of(pad)];
	PadSeen *const seen = &pads_seen[place_of(pad)];
	uint32_t bytes = pad->packet_bytes;
	if (pad->kind == PAD_XBOX) {
		const GipNews news = gip_take(data, bytes, pad->report, pad->reply, &pad->reply_bytes);
		if (news == GIP_HELLO)
			pad->greeting = 0;
		if (news != GIP_STATE)
			return;
		data = pad->report;
		bytes = GIP_REPORT;
	}
	copy(shown->report, data, bytes);
	__asm__ volatile("" : : : "memory");
	shown->reports++;
	choose_profile(pad);
	show_moved(pad, data, bytes);
	const uint32_t next = seen->newest ^ 1;
	if (!profile_apply(&pad->profile, &pad->layout, data, bytes, &seen->states[next]))
		return;
	__sync_synchronize();
	seen->newest = next;
	seen->present = true;
}

static int32_t received(UsbTransfer *transfer, int32_t status);

static void ask_for_report(Pad *pad)
{
	pad->input.buffer = inputs[place_of(pad)];
	pad->input.length = pad->packet_bytes;
	pad->input.flags = 1;
	pad->input.done = received;
	pad->input.saved_endpoint = pad->input.endpoint;
	usbd.queue(pad->node, &pad->input);
}

static int32_t received(UsbTransfer *transfer, int32_t status)
{
	Pad *const pad = (Pad *)(void *)((uint8_t *)transfer - offsetof(Pad, input));
	if (pad->leaving || status == CANCELLED)
		return 0;
	if (status >= 0) {
		pad->errors = 0;
		take_report(pad, inputs[place_of(pad)]);
	} else if (++pad->errors == ERRORS_IN_A_ROW) {
		show_stage(pad, FAILED);
		return 0;
	}
	ask_for_report(pad);
	send_next(pad);
	return 0;
}

// Starting

static bool open_endpoint(Pad *pad, int direction, UsbTransfer *transfer, uint8_t *packet_bytes)
{
	const uint8_t *const endpoint = usbd.endpoint_descriptor(pad->node, 0, INTERRUPT, direction);
	if (!endpoint)
		return false;
	const int bytes = (endpoint[4] | endpoint[5] << 8) & 0x7FF;
	if (!bytes || usbd.open(pad->node, INTERRUPT, endpoint[2], bytes, endpoint[6], transfer) < 0)
		return false;
	*packet_bytes = (uint8_t)(bytes < PAD_REPORT ? bytes : PAD_REPORT);
	return true;
}

static int32_t asked(UsbTransfer *transfer, int32_t status);

static void ask(Pad *pad, uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t bytes, void *buffer)
{
	UsbControl *const control = &pad->control;
	control->request_type = type;
	control->request = request;
	control->value[0] = (uint8_t)value;
	control->value[1] = (uint8_t)(value >> 8);
	control->index[0] = (uint8_t)index;
	control->index[1] = (uint8_t)(index >> 8);
	control->length[0] = (uint8_t)bytes;
	control->length[1] = (uint8_t)(bytes >> 8);
	control->base.buffer = buffer;
	control->base.length = bytes;
	control->base.flags = 1;
	control->base.done = asked;
	control->base.saved_endpoint = control->base.endpoint;
	usbd.queue(pad->node, control);
}

static bool learn(Pad *pad)
{
	const uint8_t *const descriptor = descriptors[place_of(pad)];
	PadShown *const shown = &driver_link.pads[place_of(pad)];
	if (pad->kind == PAD_XBOX) {
		gip_layout(&pad->layout);
		return true;
	}
	copy(shown->descriptor, descriptor, pad->descriptor_bytes);
	shown->descriptor_bytes = pad->descriptor_bytes;
	return pad_special_layout(pad->model, &pad->layout) || hid_parse(descriptor, pad->descriptor_bytes, &pad->layout);
}

static void work(Pad *pad)
{
	PadShown *const shown = &driver_link.pads[place_of(pad)];
	uint8_t unused;
	if (!(pad->input_open = open_endpoint(pad, DIRECTION_IN, &pad->input, &pad->packet_bytes)))
		return show_stage(pad, FAILED);
	pad->output_open = open_endpoint(pad, DIRECTION_OUT, &pad->output, &unused);
	pad->profile_changes = driver_link.profile_changes - 1; // so that one is chosen
	show_stage(pad, WORKING);
	shown->kind = pad->kind;
	if (pad->model == DUALSHOCK_3) {
		// It says nothing until it's told to.
		static const uint8_t START[4] = { 0x42, 0x0C, 0, 0 };
		uint8_t *const packet = outputs[place_of(pad)];
		copy(packet, START, sizeof START);
		ask(pad, 0x21, 9, 0x03F4, pad->interface, sizeof START, packet);
	}
	ask_for_report(pad);
	send_next(pad);
}

static int32_t asked(UsbTransfer *transfer, int32_t status)
{
	Pad *const pad = (Pad *)(void *)((uint8_t *)transfer - offsetof(Pad, control));
	if (pad->leaving)
		return 0;
	switch (pad->stage) {
	case CONFIGURE:
		show_stage(pad, ASK);
		if (pad->kind == PAD_XBOX) // without its headset, as some don't send the Xbox button with it
			ask(pad, 0x01, 11, 0, 1, 0, NULL);
		else
			ask(pad, 0x81, 6, 0x2200, pad->interface, pad->descriptor_bytes, descriptors[place_of(pad)]);
		break;
	case ASK:
		show_stage(pad, LEARN);
		if ((status < 0 && pad->kind == PAD_HID) || !learn(pad)) {
			show_stage(pad, FAILED);
			break;
		}
		show_stage(pad, OPEN);
		work(pad);
		break;
	default: break;
	}
	return 0;
}

void usb_add(void *node)
{
	Pad *const pad = free_pad();
	const uint8_t *const device = usbd.device_descriptor(node), *const interface = usbd.interface_descriptor(node);
	// Its place can have been taken since usb_match; then it's nobody's until it's unplugged.
	if (!pad || !device || !interface) {
		usbd.add_complete(node, 0);
		return;
	}
	const uint32_t place = place_of(pad);
	*pad = (Pad){
		.kind = (uint8_t)kind_of(interface),
		.interface = interface[2],
		.model = (uint32_t)device[9] << 24 | (uint32_t)device[8] << 16 | (uint32_t)device[11] << 8 | device[10],
	};
	pads_seen[place] = (PadSeen){ 0 };
	PadShown *const shown = &driver_link.pads[place];
	shown->model = pad->model;
	shown->user = 0xFF;
	shown->descriptor_bytes = shown->reports = 0;
	// How long its report descriptor is comes right after the interface's.
	const uint8_t *const hid = interface + interface[0];
	if (pad->kind == PAD_HID && hid[1] == HID_DESCRIPTOR)
		pad->descriptor_bytes = (uint16_t)(hid[7] | hid[8] << 8);
	pad->node = node;
	usbd.add_complete(node, 0);
	pad->control_open = usbd.open_default(node, &pad->control) >= 0;
	if (!pad->control_open || pad->kind == PAD_NONE || (pad->kind == PAD_HID && (!pad->descriptor_bytes || pad->descriptor_bytes > PAD_DESCRIPTOR)))
		return show_stage(pad, FAILED);
	show_stage(pad, CONFIGURE);
	ask(pad, 0x00, 9, 1, 0, 0, NULL);
}

// Leaving: each endpoint is closed once the one before is, then the device is let go.

static int32_t closed(UsbTransfer *transfer, int32_t status);

static void close_next(Pad *pad)
{
	void *const node = pad->node;
	while (pad->closing_step < 3) {
		UsbControl *const closing = &pad->closing[pad->closing_step];
		const int step = pad->closing_step++;
		const bool open = step == 0 ? pad->input_open : step == 1 ? pad->output_open : pad->control_open;
		if (!open)
			continue;
		closing->base.done = closed;
		closing->base.saved_endpoint = (step == 0 ? &pad->input : step == 1 ? &pad->output : &pad->control.base)->endpoint;
		if (step == 2)
			usbd.close_default(node, closing);
		else
			usbd.close(node, closing);
		return; // closed may have run already
	}
	pad->node = NULL;
	usbd.remove_complete(node);
}

static int32_t closed(UsbTransfer *transfer, int32_t status)
{
	(void)status;
	const uint32_t place = (uint32_t)((size_t)((uint8_t *)transfer - (uint8_t *)pads) / sizeof(Pad));
	close_next(&pads[place]);
	return 0;
}

void usb_remove(void *node)
{
	for (uint32_t i = 0; i < PADS; i++) {
		if (pads[i].node != node)
			continue;
		pads[i].leaving = true;
		pads_seen[i].present = false;
		driver_link.pads[i].kind = PAD_NONE;
		close_next(&pads[i]);
		return;
	}
	usbd.remove_complete(node);
}

void usb_give_back(void)
{
	for (uint32_t i = 0; i < PADS; i++) {
		if (pads[i].node && !pads[i].leaving)
			usbd.reset(pads[i].node, 1);
	}
}

uint32_t usb_refused(const UsbNode *nodes, const UsbNode *root, const UsbNode **found, uint32_t max)
{
	enum { KIND = 7, DEVICE = 2, SEVERAL_INTERFACES = 3, LEAVING = 0x80, STEPS_MAX = 512 };
	uint32_t count = 0;
	const UsbNode *node = root;
	bool back = false; // from its children
	for (int steps = 0; steps < STEPS_MAX && count < max; steps++) {
		const uint8_t kind = node->kind & KIND;
		const bool refused = kind == SEVERAL_INTERFACES ? node->child == NO_NODE : kind == DEVICE && !node->driver;
		if (!back && node != root && refused && !(node->port & LEAVING))
			found[count++] = node;
		if (!back && node->child != NO_NODE) {
			node = &nodes[node->child];
			continue;
		}
		if (node == root)
			break;
		back = node->next == NO_NODE;
		const uint8_t then = back ? node->parent : node->next;
		if (then == NO_NODE)
			break;
		node = &nodes[then];
	}
	return count;
}
