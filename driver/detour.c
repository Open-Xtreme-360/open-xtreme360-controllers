// SPDX-License-Identifier: GPL-3.0-or-later
// Origin: https://github.com/Jacckii/Xbox360-Series-Controllers-Native (GPL-3.0)
// After the one of Jacckii's Xbox360-Series-Controllers-Native (GPL-3.0). A function's first four instructions give way to a
// jump, and run from a trampoline when the original is called.
#include "driver.h"

enum { TRAMPOLINES = 3, TRAMPOLINE_WORDS = 20, REPLACED = 4, WAIT_HERE = 0x48000000 };

extern uint32_t trampolines[TRAMPOLINES][TRAMPOLINE_WORDS];

static uint32_t operation(uint32_t instruction) { return instruction >> 26; }

void write_code(uint32_t *at, uint32_t instruction)
{
	*(volatile uint32_t *)at = instruction;
	__asm__ volatile("dcbst 0, %0; sync; icbi 0, %0; sync; isync" : : "r"(at) : "memory");
}

// Goes anywhere through this register and CTR, leaving the stack alone.
static uint32_t far_branch(uint32_t *words, uint32_t scratch, uint32_t to, uint32_t condition, uint32_t link)
{
	words[0] = 0x3C000000 | scratch << 21 | to >> 16;                          // lis
	words[1] = 0x60000000 | scratch << 21 | scratch << 16 | (to & 0xFFFF); // ori
	words[2] = 0x7C0903A6 | scratch << 21;                                 // mtctr
	words[3] = 0x4C000420 | condition << 16 | link;                        // bcctr
	return 4;
}

enum { ALWAYS = 20 << 5 };

static bool uses_register(uint32_t instruction, uint32_t wanted)
{
	const uint32_t d = instruction >> 21 & 31, a = instruction >> 16 & 31, b = instruction >> 11 & 31;
	switch (operation(instruction)) {
	case 16: case 17: case 18: case 19: return false; // branches
	case 10: case 11: return a == wanted; // compares with a number
	case 23: case 30: return d == wanted || a == wanted || b == wanted;
	case 31:
		switch (instruction >> 1 & 0x3FF) {
		case 19: case 83: case 144: case 339: case 371: case 467: return d == wanted; // special registers
		default: return d == wanted || a == wanted || b == wanted;
		}
	default: return d == wanted || a == wanted;
	}
}

// How many words it took, or 0 if it can't run from elsewhere.
static uint32_t relocate(uint32_t *words, const uint32_t *at, uint32_t scratch)
{
	const uint32_t instruction = *at, here = (uint32_t)at;
	const bool relative = (instruction & 2) == 0;
	if (operation(instruction) == 18 && relative)
		return far_branch(words, scratch, here + (uint32_t)((int32_t)(instruction << 6) >> 6 & ~3), ALWAYS, instruction & 1);
	if (operation(instruction) == 16 && relative) {
		if (!(instruction & 4 << 21)) // it counts in CTR
			return 0;
		return far_branch(words, scratch, here + (uint32_t)((int32_t)(instruction << 16) >> 16 & ~3), instruction >> 16 & 0x3FF, instruction & 1);
	}
	words[0] = instruction;
	return 1;
}

// Whoever calls it meanwhile waits at its first instruction.
static void replace(uint32_t *target, const uint32_t words[REPLACED])
{
	write_code(&target[0], WAIT_HERE);
	for (uint32_t i = 1; i < REPLACED; i++)
		write_code(&target[i], words[i]);
	write_code(&target[0], words[0]);
}

void *detour_prepare(Detour *detour, uint32_t index, void *target)
{
	static const uint8_t SCRATCHES[] = { 12, 11, 0 };
	uint32_t *const code = target;
	uint32_t words[TRAMPOLINE_WORDS], count = 0, scratch = 0;
	bool found = false;
	for (uint32_t i = 0; i < sizeof SCRATCHES && !found; i++) {
		scratch = SCRATCHES[i];
		found = true;
		for (uint32_t j = 0; j < REPLACED; j++)
			found &= !uses_register(code[j], scratch);
	}
	if (!found || index >= TRAMPOLINES)
		return NULL;
	for (uint32_t i = 0; i < REPLACED; i++) {
		const uint32_t used = relocate(words + count, code + i, scratch);
		if (!used)
			return NULL;
		count += used;
	}
	count += far_branch(words + count, scratch, (uint32_t)(code + REPLACED), ALWAYS, 0);
	uint32_t *const trampoline = trampolines[index];
	for (uint32_t i = 0; i < count; i++) {
		write_code(&trampoline[i], words[i]);
		if (*(volatile uint32_t *)&trampoline[i] != words[i])
			return NULL;
	}
	for (uint32_t i = 0; i < REPLACED; i++)
		detour->original[i] = code[i];
	detour->target = code;
	return trampoline;
}

void detour_place(Detour *detour, void *hook)
{
	uint32_t words[REPLACED];
	(void)far_branch(words, 12, (uint32_t)hook, ALWAYS, 0);
	replace(detour->target, words);
	detour->placed = true;
}

void detour_remove(Detour *detour)
{
	if (detour->placed)
		replace(detour->target, detour->original);
	detour->placed = false;
}
