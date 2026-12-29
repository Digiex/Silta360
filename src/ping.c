// See ping.h.
//
// The limit is one compare-and-branch inside xam with no export leading to it, so its place is known per kernel
// build only. Three things must hold before it is touched: the build is in the table, the place lies inside the
// loaded xam, and the instructions there are the ones expected. A launcher that has the option on has already
// changed the instruction: then it is the launcher's, and it is left alone here and at unload.
//
// Retail: the places are the ones DashLaunch's source lists for its own option (dll/launch_constants.h), which
// are all the builds it has it for. The three instructions are `subf r11,r10,r11; cmplwi cr6,r11,30; bgt cr6,...`
// and the one at the listed place is replaced by a no-op, as the launcher does: the compare in 17150, 17489 and
// 17559, the branch in 9199. Those four were read in the system's own files; the other builds have not been
// read, and are written to only if they hold the same three, with the place on the compare or on the branch.
//
// Development kits: the same check is compiled the other way round, `cmplwi cr6,r29,30; ble cr6,...`, and there
// the branch is made unconditional. Read in the files of 9199, 17150 and 17489; not tried on a console.
#include "ping.h"

#include <stdint.h>

#include <xsdk/kernel.h>

#include "hook.h"

enum {
	RETAIL_BEFORE = 0x7D6A5850, // subf r11,r10,r11
	RETAIL_STOCK = 0x2B0B001E,  // cmplwi cr6,r11,30
	RETAIL_AFTER_HIGH = 0x4199, // bgt cr6
	NOP = 0x60000000,
	KIT_BEFORE = 0x2B1D001E, // cmplwi cr6,r29,30
	KIT_STOCK_HIGH = 0x4099, // ble cr6
	KIT_REMOVED_HIGH = 0x4800, // b
};

static const struct {
	uint16_t build;
	uint32_t address;
} RETAIL[] = {
	{ 9199, 0x819831A8 },  { 12611, 0x8191D33C }, { 12625, 0x8191D64C }, { 13146, 0x8191DC44 }, { 13599, 0x81920BCC },
	{ 13604, 0x81920C2C }, { 14699, 0x8174E864 }, { 14717, 0x8174E704 }, { 14719, 0x8174E704 }, { 15574, 0x8174E1DC },
	{ 16197, 0x8174F9C4 }, { 16202, 0x8174F9D4 }, { 16203, 0x8174FC7C }, { 16537, 0x8175051C }, { 16547, 0x817505DC },
	{ 16747, 0x817505DC }, { 16756, 0x817505DC }, { 16767, 0x817505DC }, { 17148, 0x8175055C }, { 17150, 0x817503AC },
	{ 17349, 0x817510FC }, { 17489, 0x81753248 }, { 17502, 0x81753570 }, { 17511, 0x817536D0 }, { 17526, 0x817539C8 },
	{ 17544, 0x81753D38 }, { 17559, 0x81754230 },
}, KIT[] = {
	{ 9199, 0x81A8AF2C }, { 17150, 0x81888FA0 }, { 17489, 0x8188BE38 },
};

static uint32_t removed_at, removed_word, written_word;

// Whether the place and the instructions around it are inside the loaded module and readable.
static int inside(const LDR_DATA_TABLE_ENTRY *entry, uint32_t address)
{
	return address >= entry->image_base + 8 && address - entry->image_base < entry->image_size - 4 &&
		MmIsAddressValid((const void *)(uintptr_t)(address - 8)) && MmIsAddressValid((const void *)(uintptr_t)(address + 4));
}

static uint32_t word_at(uint32_t address)
{
	return *(const volatile uint32_t *)(uintptr_t)address;
}

static int remove_at(uint32_t address, uint32_t now, uint32_t with)
{
	if (hook_write(address, &with, 1))
		return PING_FAILED;
	removed_word = now;
	written_word = with;
	removed_at = address;
	return PING_REMOVED;
}

int ping_limit_remove(void)
{
	if (removed_at)
		return PING_REMOVED;
	HANDLE xam;
	if (XexGetModuleHandle("xam.xex", &xam) != 0 || !xam)
		return PING_UNKNOWN;
	const LDR_DATA_TABLE_ENTRY *const entry = (const LDR_DATA_TABLE_ENTRY *)(uintptr_t)xam;
	const uint16_t build = XboxKrnlVersion->build;
	int result = PING_UNKNOWN;
	// A retail console and a development kit can have the same build number: what is there decides.
	for (uint32_t i = 0; i < sizeof RETAIL / sizeof RETAIL[0]; i++) {
		const uint32_t address = RETAIL[i].address;
		if (RETAIL[i].build != build || !inside(entry, address))
			continue;
		result = PING_DIFFERENT;
		const uint32_t now = word_at(address), before = word_at(address - 4);
		// The place is the compare...
		if (before == RETAIL_BEFORE && word_at(address + 4) >> 16 == RETAIL_AFTER_HIGH) {
			if (now == NOP)
				return PING_ALREADY;
			if (now == RETAIL_STOCK)
				return remove_at(address, now, NOP);
		}
		// ...or the branch after it.
		if (before == RETAIL_STOCK && word_at(address - 8) == RETAIL_BEFORE) {
			if (now == NOP)
				return PING_ALREADY;
			if (now >> 16 == RETAIL_AFTER_HIGH)
				return remove_at(address, now, NOP);
		}
	}
	for (uint32_t i = 0; i < sizeof KIT / sizeof KIT[0]; i++) {
		const uint32_t address = KIT[i].address;
		if (KIT[i].build != build || !inside(entry, address))
			continue;
		result = PING_DIFFERENT;
		const uint32_t now = word_at(address);
		if (word_at(address - 4) != KIT_BEFORE)
			continue;
		// The branch keeps where it goes: only its condition changes. A conditional branch reaches less far
		// than an unconditional one, so the distance always fits.
		const uint32_t always = ((uint32_t)KIT_REMOVED_HIGH << 16) | (now & 0xFFFC);
		if (now >> 16 == KIT_REMOVED_HIGH && !(now & 3))
			return PING_ALREADY;
		if (now >> 16 == KIT_STOCK_HIGH && !(now & 0x8003))
			return remove_at(address, now, always);
	}
	return result;
}

int ping_limit_restore(void)
{
	if (!removed_at)
		return 0;
	if (word_at(removed_at) != written_word)
		return 0; // changed by other software since: theirs now
	if (hook_write(removed_at, &removed_word, 1))
		return 1;
	removed_at = 0;
	return 0;
}
