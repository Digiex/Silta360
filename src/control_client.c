// The app's side of control.h: finds the loaded plugin's control table and calls through it.
#include "load.h"

#include <stddef.h>

#include "xsdk/kernel.h"

static const char PLUGIN_NAME[] = "silta360.xex";

static const silta_control_table *found;
static uint32_t found_in; // the image base the table was found in

// The table of the plugin that is loaded now, or NULL. The module is looked up every time: a plugin that was
// unloaded leaves nothing to call.
static int valid(const silta_control_table *candidate)
{
	static const char MAGIC[16] = SILTA_CONTROL_MAGIC;
	int same = 1;
	for (uint32_t c = 0; c < sizeof MAGIC; c++)
		same &= candidate->magic[c] == MAGIC[c];
	return same && candidate->self == (uint32_t)(uintptr_t)candidate && candidate->version == SILTA_CONTROL_VERSION &&
		candidate->request && candidate->state;
}

static const silta_control_table *table(void)
{
	static const char MAGIC[16] = SILTA_CONTROL_MAGIC;
	HANDLE module;
	if (XexGetModuleHandle(PLUGIN_NAME, &module) != 0 || !module)
		return NULL;
	const LDR_DATA_TABLE_ENTRY *const entry = (const LDR_DATA_TABLE_ENTRY *)(uintptr_t)module;
	// Checked again every time: another build of the plugin may have been loaded at the same address since.
	if (found && found_in == entry->image_base && valid(found))
		return found;
	found = NULL;
	const uint32_t *const start = (const uint32_t *)(uintptr_t)entry->image_base;
	const uint32_t words = entry->image_size / 4;
	const uint32_t first = *(const uint32_t *)(const void *)MAGIC;
	for (uint32_t i = 0; i + sizeof(silta_control_table) / 4 <= words; i++)
		if (start[i] == first && valid((const silta_control_table *)&start[i])) {
			found = (const silta_control_table *)&start[i];
			found_in = entry->image_base;
			break;
		}
	return found;
}

int32_t silta_request(const char *command)
{
	const silta_control_table *const control = table();
	return control ? control->request(command) : SILTA_NOT_LOADED;
}

int32_t silta_state(silta_state_t *out, uint32_t bytes)
{
	const silta_control_table *const control = table();
	return control ? control->state(out, bytes) : SILTA_NOT_LOADED;
}
