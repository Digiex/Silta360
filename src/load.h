// Loading the plugin from a running title: by an app, a dashboard or the development loader.
#ifndef SILTA_LOAD_H
#define SILTA_LOAD_H

#include <stdint.h>

#include "control.h"

enum {
	SILTA_LOAD_ALREADY = 1,           // a module of that name is loaded; nothing done
	SILTA_LOAD_BUSY = -1,             // another load is under way
	SILTA_LOAD_NO_KERNEL_CALL = -2,   // the kernel's loader wasn't found
	SILTA_LOAD_NO_THREAD = -3,        // the system thread couldn't be made
	SILTA_LOAD_TIMEOUT = -4,          // the load didn't end in time; it may still
	SILTA_LOAD_BAD_PATH = -5,
};

// Loads the system plugin at path, a device path (the plugin's file under "\\Device\\Harddisk0\\Partition1", for
// one on the hard drive), so that it stays loaded across titles until the console restarts. 0 when it loaded,
// SILTA_LOAD_ALREADY when it was, a negative SILTA_LOAD_ value, or the kernel's status (0xC...... as a negative
// number) when the kernel refused it. One call at a time.
int32_t silta_load(const char *path);

// The same for a plugin file given relative to the running title's folder, such as "silta360.xex" or
// "Plugins\\silta360\\silta360.xex".
int32_t silta_load_near(const char *relative);

// Whether a module with this file name, such as "silta360.xex", is loaded.
int32_t silta_is_loaded(const char *name);

// To the loaded plugin, which must be named "silta360.xex" (control.h): a one-line command, and what it is doing.
// 0, SILTA_NOT_LOADED, or SILTA_REQUEST_BUSY when the request before hasn't been taken yet.
int32_t silta_request(const char *command);
int32_t silta_state(silta_state_t *out, uint32_t bytes);

#endif
