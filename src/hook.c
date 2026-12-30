// See hook.h.
//
// Other software on a modified console watches system functions the same way, and this is written to live with it:
// - The jump is four instructions that hold the whole address and use only r11 and the count register, which a
//   function does not expect to survive a call. It does not depend on where it is, so software that hooks the
//   same function later can move it to its own bridge as it would move any four instructions.
// - A function already hooked starts with someone else's jump. A relative branch there is rewritten for the
//   bridge's address, an absolute jump is copied as it is, and so their handler still runs, after ours.
// - A relative branch among the first four instructions keeps working. An unconditional one becomes a far jump; a
//   conditional one becomes the same conditional reaching a far jump, so it can hold a full address. A branch that
//   targets the prologue itself (a short skip forward) is pointed at that instruction's copy in the bridge, not
//   at the overwritten original.
// - The module's export table and the callers' import stubs are not touched: software that looks a function up
//   by address, or redirects a title's imports, finds what it expects.
// - A hook is taken out only if the function still starts with our jump.
#include "hook.h"

#include <xsdk/kernel.h>

enum {
	LIS_R11 = 0x3D600000,
	ORI_R11 = 0x616B0000,
	MTCTR_R11 = 0x7D6903A6,
	BCTR = 0x4E800420,
	BCTRL = 0x4E800421,
	STW_R11_RED = 0x9161FFF8, // stw r11,-8(r1): park r11 in the stack red zone
	LWZ_R11_RED = 0x8161FFF8, // lwz r11,-8(r1): bring it back
	PAGE_EXECUTE_READ = 0x20,
	PAGE_EXECUTE_READWRITE = 0x40,
};

// Zeroes would do, but tools that list a module's code take them for bad instructions: these are no-ops.
__asm__(".section .text\n.balign 4\n.globl silta_hook_bridges\nsilta_hook_bridges:\n.fill 266, 4, 0x60000000\n.previous\n");

_Static_assert(HOOK_BRIDGES * HOOK_BRIDGE_WORDS == 266, "the .fill above");

// The jump written over the function's first instructions. It clobbers r11, which is why it may only go where the
// function has not yet set r11 up: at the very entry.
static int far_jump(uint32_t *out, uint32_t to, int link)
{
	out[0] = LIS_R11 | (to >> 16);
	out[1] = ORI_R11 | (to & 0xFFFF);
	out[2] = MTCTR_R11;
	out[3] = link ? BCTRL : BCTR;
	return 4;
}

// The same jump, but r11 is kept: the function's own prologue uses r11 across the point where its instructions are
// relocated (XNetRegisterKey does `mr r11,r3` and reads it far below), so a bridge jump must leave r11 alone. It
// is parked below the stack pointer for the four instructions between, which no call interrupts.
static int far_jump_keep(uint32_t *out, uint32_t to, int link)
{
	out[0] = STW_R11_RED;
	out[1] = LIS_R11 | (to >> 16);
	out[2] = ORI_R11 | (to & 0xFFFF);
	out[3] = MTCTR_R11;
	out[4] = LWZ_R11_RED;
	out[5] = link ? BCTRL : BCTR;
	return 6;
}

// The absolute address a branch at source reaches: opcode 18 is b/bl (26-bit reach), 16 is bc (14-bit reach). The
// AA bit (2) makes the field itself the address; otherwise it is added to the branch's own address.
static uint32_t branch_target(uint32_t word, uint32_t source)
{
	const int wide = (word >> 26) == 18;
	uint32_t field = word & (wide ? 0x03FFFFFCu : 0x0000FFFCu);
	const uint32_t sign = wide ? 0x02000000u : 0x00008000u;
	if (field & sign)
		field |= ~(sign * 2u - 1u);
	return (word & 2) ? field : source + field;
}

// How many words instruction i of the prologue takes in the bridge, given that bridge far jumps keep r11 (six words).
static int reloc_words(uint32_t word)
{
	const uint32_t opcode = word >> 26, relative = !(word & 2);
	if (opcode == 18 && relative)
		return 6; // b/bl -> far jump (keeping r11)
	if (opcode == 16 && relative)
		return 8; // bc -> the bc, a skip, and a far jump (keeping r11)
	return 1; // copied as it is
}

// Write instructions over code and flush them into the instruction stream. A modified console's image pages read
// as execute-only through MmQueryAddressProtect even where a store to them lands, and it refuses to add a write
// bit (MmSetAddressProtect is a no-op, NtProtectVirtualMemory returns STATUS_INVALID_PARAMETER). So the write is
// attempted and then checked by reading it back, rather than gated on the reported protection. The request to
// make the page writable is still made first, for consoles where it is honoured. 2 when the write did not land.
static int write_code(uint32_t address, const uint32_t *words, int count);

int hook_write(uint32_t address, const uint32_t *words, int count)
{
	return write_code(address, words, count);
}

static int write_code(uint32_t address, const uint32_t *words, int count)
{
	const uint32_t first = address & ~0xFFFu, bytes = ((address + 4u * (uint32_t)count + 0xFFF) & ~0xFFFu) - first;
	if (!MmIsAddressValid((const void *)(uintptr_t)address) ||
		!MmIsAddressValid((const void *)(uintptr_t)(address + 4u * (uint32_t)count - 1)))
		return 2;
	// A development console keeps code pages read-only for good, and a store to one is an error there, not a
	// write that does not land. Its debug monitor writes memory for the tools that talk to it, so there the
	// write goes through the monitor. Every other console is written as before, monitor loaded or not.
	enum { MONITOR_WRITE = 40, CONSOLE_FLAGS = 0x8E038610, RETAIL = 0x8000 };
	HANDLE monitor = 0;
	void *write = NULL;
	const int development = MmIsAddressValid((const void *)(uintptr_t)CONSOLE_FLAGS) &&
		!(*(const volatile uint32_t *)(uintptr_t)CONSOLE_FLAGS & RETAIL);
	if (development && XexGetModuleHandle("xbdm.xex", &monitor) == 0 && NT_SUCCESS(XexGetProcedureAddress(monitor, MONITOR_WRITE, &write)) && write) {
		uint32_t done = 0;
		const int32_t status = ((int32_t (*)(uint32_t, uint32_t, const void *, uint32_t *))write)(address, 4u * (uint32_t)count,
			words, &done);
		const volatile uint32_t *const now = (const volatile uint32_t *)(uintptr_t)address;
		for (int i = 0; i < count; i++)
			__asm__ volatile("icbi 0,%0; sync; isync" : : "r"(address + 4u * (uint32_t)i) : "memory");
		for (int i = 0; i < count; i++) {
			if (now[i] != words[i])
				return 2;
		}
		return status < 0 ? 2 : 0;
	}
	const uint32_t before = MmQueryAddressProtect(address);
	MmSetAddressProtect((void *)(uintptr_t)first, bytes, PAGE_EXECUTE_READWRITE); // honoured on some consoles, a no-op on others
	volatile uint32_t *const code = (volatile uint32_t *)(uintptr_t)address;
	for (int i = 0; i < count; i++)
		code[i] = words[i];
	for (int i = 0; i < count; i++)
		__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; sync; isync" : : "r"(address + 4u * (uint32_t)i) : "memory");
	MmSetAddressProtect((void *)(uintptr_t)first, bytes, before ? before : PAGE_EXECUTE_READ);
	for (int i = 0; i < count; i++) {
		if (code[i] != words[i])
			return 2;
	}
	return 0;
}

int hook_install(hook *h, uint32_t target, void *handler, uint32_t *bridge)
{
	if ((target & 3) || !MmIsAddressValid((const void *)(uintptr_t)target) ||
		!MmIsAddressValid((const void *)(uintptr_t)(target + 4 * HOOK_WORDS - 1)))
		return 1;
	const uint32_t *const code = (const uint32_t *)(uintptr_t)target;
	const uint32_t region = 4u * HOOK_WORDS, bridge_addr = (uint32_t)(uintptr_t)bridge;
	uint32_t moved[HOOK_BRIDGE_WORDS], jump[HOOK_WORDS];

	// Pass one: refuse anything that is not plain code, and find where each instruction will sit in the bridge,
	// so a branch into the prologue can be aimed at the copy rather than at the overwritten original.
	uint32_t at[HOOK_WORDS + 1];
	at[0] = 0;
	int linked = 0;
	for (int i = 0; i < HOOK_WORDS; i++) {
		const uint32_t word = code[i];
		if (!word)
			return 1; // Not code.
		// mflr after a call among these instructions means the function reads its own address and would read
		// the bridge's instead: refused rather than moved wrongly. Before any call it only keeps the caller's
		// return address, as the usual start of a function does (mflr, a call that saves registers, then the
		// new stack frame). The return address is saved just below the stack pointer, where the bridge's last
		// jump parks r11: so the new frame has to be made among these instructions too, before that jump.
		if ((word & 0xFC1FFFFF) == 0x7C0802A6) {
			if (linked)
				return 1;
			int framed = 0;
			for (int j = i + 1; j < HOOK_WORDS; j++)
				framed |= (code[j] & 0xFFFF0000) == 0x94210000; // stwu r1,-N(r1)
			if (!framed)
				return 1;
		}
		if ((word >> 26 == 18 || word >> 26 == 16) && (word & 1))
			linked = 1;
		at[i + 1] = at[i] + (uint32_t)reloc_words(word);
		h->before[i] = word;
	}

	// Pass two: lay the instructions down, each branch now reaching a full address.
	int words = 0;
	for (int i = 0; i < HOOK_WORDS; i++) {
		const uint32_t word = code[i], opcode = word >> 26, relative = !(word & 2);
		const uint32_t source = target + 4u * (uint32_t)i;
		if ((opcode == 18 || opcode == 16) && relative) {
			const uint32_t dest = branch_target(word, source);
			const uint32_t to = (dest >= target && dest < target + region)
				? bridge_addr + 4u * at[(dest - target) / 4]
				: dest;
			if (opcode == 18) {
				words += far_jump_keep(moved + words, to, word & 1);
			} else {
				moved[words] = (word & 0xFFFF0000) | (2u << 2); // same bc, reaching the far jump two words on
				moved[words + 1] = 0x48000000 | 28u; // else skip the six-word far jump, on to the next instruction
				far_jump_keep(moved + words + 2, to, word & 1);
				words += 8;
			}
		} else {
			moved[words++] = word;
		}
	}
	words += far_jump_keep(moved + words, target + region, 0); // the jump back keeps r11, which the body may hold
	far_jump(jump, (uint32_t)(uintptr_t)handler, 0); // the entry jump: nothing of the function's is live here
	// The bridge first: once the jump is there, calls come.
	if (write_code((uint32_t)(uintptr_t)bridge, moved, words))
		return 2;
	h->bridge = bridge;
	h->handler = (uint32_t)(uintptr_t)handler;
	if (write_code(target, jump, HOOK_WORDS))
		return 2;
	h->target = target;
	return 0;
}

int hook_remove(hook *h)
{
	if (!h->target)
		return 0;
	const uint32_t *const code = (const uint32_t *)(uintptr_t)h->target;
	uint32_t jump[HOOK_WORDS];
	far_jump(jump, h->handler, 0);
	for (int i = 0; i < HOOK_WORDS; i++) {
		if (code[i] != jump[i])
			return 1;
	}
	if (write_code(h->target, h->before, HOOK_WORDS))
		return 1;
	h->target = 0;
	return 0;
}
