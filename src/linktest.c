// Development test title, for testing the plugin's automatic lobbies and host detection without a game. It loads
// the plugin itself and turns automatic lobbies on, so the plugin watches this title's own system calls. Then it
// does what a game that hosts does: makes a session key, registers it and stays silent; then takes the key back
// and sends System Link broadcasts, as a game looking for sessions does. It never exits, because the plugin it
// loaded into this title would be torn down with it and leave the system calls it hooked pointing at freed
// memory; the test ends by restarting the console. (A plugin loaded to persist, from the slot, does not have this
// problem: it outlives every title.) Its title ID is xsdk's default.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

#include "load.h"

int xsdk_network_start(void); // xsdk's socket layer: starts the title's network

enum { CALLER_TITLE = 1, PORT = 3074, SOL_SOCKET_ = 0xFFFF, SO_BROADCAST_ = 0x20, HOST_SECONDS = 60, SEND_SECONDS = 30, QUIET_SECONDS = 240,
	ORDINAL_CREATE_KEY = 0x36, ORDINAL_REGISTER_KEY = 0x37, ORDINAL_UNREGISTER_KEY = 0x38 };

typedef struct {
	uint16_t family;
	uint16_t port;
	uint32_t address;
	uint8_t zero[8];
} ADDRESS;

static void show(const char *when)
{
	silta_state_t state = { 0 };
	const int32_t got = silta_state(&state, sizeof state);
	xsdk_log_write("linktest: %s: state %d, automatic %u, in a room %u, lobby %u, title %08X, relays %u, peers %u, out %u",
		when, (int)got, (unsigned)state.automatic, (unsigned)state.in_room, (unsigned)state.in_lobby,
		(unsigned)state.title_id, (unsigned)state.relays_up, (unsigned)state.peers, (unsigned)state.frames_out);
	xsdk_log_write("linktest: %s: hosts can be told %u, hosting %u", when, (unsigned)state.host_watch, (unsigned)state.hosting);
}

// The system's network library keeps the session keys; the calls are found by ordinal.
static void *network_call(uint32_t ordinal)
{
	HANDLE xam = 0;
	void *address = NULL;
	if (XexGetModuleHandle("xam.xex", &xam) != 0 || !NT_SUCCESS(XexGetProcedureAddress(xam, ordinal, &address)))
		return NULL;
	return address;
}

int main(void)
{
	// Load the plugin from beside this title and turn automatic lobbies on, so it watches our own calls.
	char path[256];
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	const char *const slash = strrchr(self, '\\');
	if (slash && snprintf(path, sizeof path, "%.*s\\silta360.xex", (int)(slash - self), self) < (int)sizeof path) {
		const int32_t status = silta_load(path);
		xsdk_log_write("linktest: load %s: 0x%08X", path, (unsigned)status);
		sleep(2);
		xsdk_log_write("linktest: automatic on: %d", (int)silta_request("a 1"));
		sleep(3); // the plugin installs its hooks on the next tick
	} else {
		xsdk_log_write("linktest: no folder in %s", self);
	}
	if (xsdk_network_start()) {
		xsdk_log_write("linktest: no network");
		return 1;
	}
	// Not marked insecure: the stack sends its broadcasts as System Link frames.
	const int32_t handle = NetDll_socket(CALLER_TITLE, 2, 2, 17);
	const uint32_t on = 1;
	const ADDRESS all = { 2, PORT, 0xFFFFFFFF, { 0 } };
	const int32_t option = NetDll_setsockopt(CALLER_TITLE, handle, SOL_SOCKET_, SO_BROADCAST_, &on, sizeof on);
	xsdk_log_write("linktest: socket %d, broadcast option %d", (int)handle, (int)option);
	int32_t (*const create)(uint32_t, uint8_t *, uint8_t *) = network_call(ORDINAL_CREATE_KEY);
	int32_t (*const enter)(uint32_t, const uint8_t *, const uint8_t *) = network_call(ORDINAL_REGISTER_KEY);
	int32_t (*const withdraw)(uint32_t, const uint8_t *) = network_call(ORDINAL_UNREGISTER_KEY);
	static uint8_t key_id[8], key[16];
	if (create && enter && withdraw) {
		const int32_t made = create(CALLER_TITLE, key_id, key);
		const int32_t entered = enter(CALLER_TITLE, key_id, key);
		xsdk_log_write("linktest: session key made %d, registered %d", (int)made, (int)entered);
	} else {
		xsdk_log_write("linktest: no session key calls");
	}
	show("after making a session key"); // the plugin should now report hosting
	sleep(HOST_SECONDS);
	show("after the silent minute");
	if (withdraw)
		xsdk_log_write("linktest: session key unregistered %d", (int)withdraw(CALLER_TITLE, key_id));
	sleep(5);
	show("after taking the key back"); // the plugin should no longer report hosting
	static const char payload[32] = "Silta360 link test";
	int32_t sent = 0;
	for (int second = 0; second < SEND_SECONDS; second++) {
		sent = NetDll_sendto(CALLER_TITLE, handle, payload, sizeof payload, 0, &all, sizeof all);
		if (second == 0 || second == SEND_SECONDS - 1)
			xsdk_log_write("linktest: sendto %d", (int)sent);
		if (second == 20)
			show("after 20 s of broadcasts");
		sleep(1);
	}
	show("broadcasts end");
	// Do not exit: see the file's top. The console is restarted to end the test.
	for (;;) {
		sleep(QUIET_SECONDS);
		show("still running");
	}
	return 0;
}
