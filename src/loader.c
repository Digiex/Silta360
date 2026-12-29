// Development loader: a title that loads silta360.xex from beside itself, asks it for its state and exits; the
// plugin stays loaded until the console restarts. An app or dashboard does the same through silta_load (load.h), or siltaload.dll.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

#include "load.h"

static const char MODULE_NAME[] = "silta360.xex";

int main(void)
{
	xsdk_log_write("loader: kernel %u.%u.%u.%u", XboxKrnlVersion->major, XboxKrnlVersion->minor,
		XboxKrnlVersion->build, XboxKrnlVersion->qfe);
	char path[256];
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	const char *const slash = strrchr(self, '\\');
	if (!slash || snprintf(path, sizeof path, "%.*s\\%s", (int)(slash - self), self, MODULE_NAME) >= (int)sizeof path) {
		xsdk_log_write("loader: no folder in %s", self);
		return 1;
	}
	const int32_t status = silta_load(path);
	xsdk_log_write("loader: %s: %s, 0x%08X", path,
		status == 0 ? "loaded" : status == SILTA_LOAD_ALREADY ? "loaded already" : "not loaded", (unsigned)status);
	// Long enough for the plugin's thread to start before the title ends.
	if (status == 0)
		sleep(2);
	// The control channel, as an app would use it.
	silta_state_t state;
	const int32_t got = silta_state(&state, sizeof state);
	xsdk_log_write("loader: state %d: in a room %u, relays %u of %u, peers %u, frames out %u in %u, clock %u (%s)",
		(int)got, (unsigned)state.in_room, (unsigned)state.relays_up, (unsigned)state.relays, (unsigned)state.peers,
		(unsigned)state.frames_out, (unsigned)state.frames_in, (unsigned)state.unix_time,
		state.clock_from_network ? "network" : "console");
	// A plugin older than these fields leaves them empty.
	xsdk_log_write("loader: plugin version \"%.15s\", newer release found \"%.15s\"", state.version, state.update);
	xsdk_log_write("loader: request (automatic lobbies off): %d", (int)silta_request("a 0"));
	return status == 0 || status == SILTA_LOAD_ALREADY ? 0 : 1;
}
