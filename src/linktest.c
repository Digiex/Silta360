// Development test title, for testing the plugin's automatic lobbies without a game: silent for a minute, as a
// game that hosts is, then sends System Link broadcasts for half a minute, as a game looking for sessions does,
// then is silent again. Its title ID is xsdk's default.
#include <stdint.h>
#include <unistd.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

#include "load.h"

int xsdk_network_start(void); // xsdk's socket layer: starts the title's network

enum { CALLER_TITLE = 1, PORT = 3074, SOL_SOCKET_ = 0xFFFF, SO_BROADCAST_ = 0x20, HOST_SECONDS = 60, SEND_SECONDS = 30, QUIET_SECONDS = 150 };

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
}

int main(void)
{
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
	show("start");
	sleep(HOST_SECONDS);
	show("after the silent minute");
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
	sleep(QUIET_SECONDS);
	show("after the quiet time");
	return 0;
}
