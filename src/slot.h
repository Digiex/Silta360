// Starting the plugin with the console, on consoles whose launcher loads plugins from the slots in its launch.ini.
// For apps; see docs/LOADING.md for what can go wrong with a plugin loaded that early.
#ifndef SILTA_SLOT_H
#define SILTA_SLOT_H

#include <stdint.h>

enum {
	SILTA_SLOT_NO_FILE = 0, // no launch.ini on the first USB drive or the hard drive: no such launcher, or it has no file
	SILTA_SLOT_OFF = 1,     // there is a launch.ini, and the plugin is in none of its slots
	SILTA_SLOT_ON = 2,      // the plugin is in a slot
	SILTA_SLOT_FULL = -20,  // every slot holds something else
	SILTA_SLOT_IO = -21,    // the file could not be read or written
	SILTA_SLOT_PATH = -22,  // the plugin is on a drive the launcher has no name for, or its path is too long
	SILTA_SLOT_BIG = -23,   // the file is larger than this code handles
};

// |relative| is the plugin's file from the running title's folder, as for silta_load_near.
// Which of SILTA_SLOT_NO_FILE, _OFF and _ON holds, or a negative value.
int32_t silta_slot_state(const char *relative);

// Puts the plugin in the first free slot (on != 0) or takes it out of the slot it is in. Only that one line of
// the file changes. The file as it was is kept beside it as launch.ini.before-silta360, the first time only.
// The state afterwards, or a negative value with nothing changed.
int32_t silta_slot_set(const char *relative, int32_t on);

#endif
