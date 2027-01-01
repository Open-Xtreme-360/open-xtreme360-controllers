// SPDX-License-Identifier: GPL-3.0-or-later
// Room for detour.c to write the start of the functions it replaces. In .text, as data doesn't run on this console.
	.text
	.globl trampolines
	.balign 16
trampolines:
	.space 3 * 20 * 4
