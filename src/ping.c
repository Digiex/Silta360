// See ping.h.
//
// The limit is one instruction inside xam with no export leading to it, so its place is known per kernel build
// only. Three things must hold before it is touched: the build is in the table, the place lies inside the loaded
// xam, and the instruction there is the one that build ships. A launcher that has the option on has already put a
// no-op there: then it is the launcher's, and it is left alone here and at unload.
#include "ping.h"

#include <stdint.h>

#include <xsdk/kernel.h>

#include "hook.h"

enum { NOP = 0x60000000 };

static const struct {
	uint16_t build;
	uint32_t address, stock;
} PLACES[] = {
	{ 17559, 0x81754230, 0x2B0B001E },
};

static uint32_t removed_at, removed_word;

int ping_limit_remove(void)
{
	if (removed_at)
		return PING_REMOVED;
	HANDLE xam;
	if (XexGetModuleHandle("xam.xex", &xam) != 0 || !xam)
		return PING_UNKNOWN;
	const LDR_DATA_TABLE_ENTRY *const entry = (const LDR_DATA_TABLE_ENTRY *)(uintptr_t)xam;
	for (uint32_t i = 0; i < sizeof PLACES / sizeof PLACES[0]; i++) {
		const uint32_t address = PLACES[i].address;
		if (PLACES[i].build != XboxKrnlVersion->build)
			continue;
		if (address < entry->image_base || address - entry->image_base >= entry->image_size ||
			!MmIsAddressValid((const void *)(uintptr_t)address))
			return PING_UNKNOWN;
		const uint32_t now = *(const volatile uint32_t *)(uintptr_t)address;
		if (now == NOP)
			return PING_ALREADY;
		if (now != PLACES[i].stock)
			return PING_DIFFERENT;
		const uint32_t nop = NOP;
		if (hook_write(address, &nop, 1))
			return PING_FAILED;
		removed_word = now;
		removed_at = address;
		return PING_REMOVED;
	}
	return PING_UNKNOWN;
}

int ping_limit_restore(void)
{
	if (!removed_at)
		return 0;
	if (*(const volatile uint32_t *)(uintptr_t)removed_at != NOP)
		return 0; // changed by other software since: theirs now
	if (hook_write(removed_at, &removed_word, 1))
		return 1;
	removed_at = 0;
	return 0;
}
