// silta360.xex: the room code as an Xbox 360 system plugin. Commands arrive on UDP port 4703, one per datagram.
// A build with LOG_ADDRESS also sends every log line to that address (UDP port 4701), and one with LOG_FILE
// writes them to that file:
//   j ROOM   join the room ROOM, and keep it        l   leave it, and forget it        s   state and memory
//   t        TLS to the first relay alone   q   leave and unload
// While in a room it carries the console's System Link frames: those the console sends go to the room's peers, and
// the peers' frames are handed to the console's network stack as received.
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/plugin.h"

#include "plat.h"
#include "room.h"
#include "roots.h"
#include "ws.h"

// A development PC's IPv4 address as a 32-bit number, 0 for no log over the network.
#ifndef LOG_ADDRESS
#define LOG_ADDRESS 0
#endif

int plat_xenon_start(uint32_t arena_bytes, uint32_t log_address, uint16_t log_port);
void plat_xenon_stop(void);
void plat_xenon_release(void);
void plat_xenon_memory(uint32_t *base, uint32_t *bytes, uint32_t *used, uint32_t *peak, uint32_t *failed);
uint32_t plat_xenon_threads(void);
uint32_t juice_shim_threads(void);
void plat_xenon_log_file(int on);
void plat_xenon_log_socket(void);
int plat_xenon_sntp(const char *host, uint32_t timeout_ms);
int32_t plat_xenon_read_file(const char *path, char *out, uint32_t max);
int32_t plat_xenon_write_file(const char *path, const char *data, uint32_t bytes);
void ice_set_debug(int on);

#ifndef CONTROL_PORT
#define CONTROL_PORT 4703
#endif
enum {
	CALLER_TITLE = 1,
	CALLER_SYSTEM = 2,
	LOG_PORT = 4701,
	ARENA_BYTES = 2 * 1024 * 1024,
	ORDINAL_SET_CALLBACKS = 109,
	ORDINAL_RECV = 111,
	FRAME_BYTES = 1514,
	SLOTS = 64,
	MACS = 32,
};

typedef int32_t (*SetCallbacksCall)(uint32_t caller, void *transmit, void *receive, void *context, uint32_t unknown);
typedef int32_t (*FrameCall)(uint32_t caller, void *frame, uint32_t length);

typedef struct {
	uint16_t family;
	uint16_t port;
	uint32_t address;
	uint8_t zero[8];
} ADDRESS;

static const char *const relays[] = { "wss://nos.lol", "wss://relay.nostr.net", "wss://relay.snort.social" };

// The frame bridge. The transmit callback runs inside the network stack, so it only copies; a thread sends.
static struct {
	room *joined;
	plat_mutex *mutex;
	SetCallbacksCall set_callbacks;
	FrameCall inject;
	volatile uint32_t registered, stop, running, next;
	volatile uint32_t out, out_directed, in, dropped, refused;
	struct {
		uint8_t mac[6];
		uint64_t peer;
	} macs[MACS];
	int mac_count;
	struct {
		volatile uint32_t length;
		uint8_t bytes[FRAME_BYTES];
	} slot[SLOTS];
} bridge;

// A System Link frame: IPv4 from 0.0.0.1.
static int link_frame(const uint8_t *frame, uint32_t length)
{
	return length >= 34 && length <= FRAME_BYTES && frame[12] == 0x08 && frame[13] == 0x00 && frame[26] == 0 &&
		frame[27] == 0 && frame[28] == 0 && frame[29] == 1;
}

static uint32_t on_transmit(void *context, uint8_t *frame, uint32_t length)
{
	if (!context || !frame || !link_frame(frame, length))
		return 0;
	const uint32_t index = __sync_fetch_and_add(&bridge.next, 1) % SLOTS;
	bridge.slot[index].length = 0;
	for (uint32_t i = 0; i < length; i++)
		bridge.slot[index].bytes[i] = frame[i];
	bridge.slot[index].length = length;
	return 0; // Not consumed: it also goes out on the wire.
}

static uint32_t on_receive(void *context, uint8_t *frame, uint32_t length)
{
	(void)context;
	(void)frame;
	(void)length;
	return 0;
}

static void sender(void *context)
{
	(void)context;
	static uint8_t frame[FRAME_BYTES];
	uint32_t sent = bridge.next;
	while (!bridge.stop) {
		const uint32_t next = bridge.next;
		if (next - sent > SLOTS) {
			bridge.dropped += next - sent - SLOTS;
			sent = next - SLOTS;
		}
		if (sent == next) {
			plat_sleep(1);
			continue;
		}
		const uint32_t length = bridge.slot[sent % SLOTS].length;
		if (!length) {
			plat_sleep(1); // Still being copied in.
			continue;
		}
		memcpy(frame, bridge.slot[sent % SLOTS].bytes, length);
		sent++;
		uint64_t peer = 0;
		int known = 0;
		if (!(frame[0] & 1)) {
			plat_lock(bridge.mutex);
			for (int i = 0; i < bridge.mac_count && !known; i++)
				if (!memcmp(bridge.macs[i].mac, frame, 6)) {
					peer = bridge.macs[i].peer;
					known = 1;
				}
			plat_unlock(bridge.mutex);
		}
		if (known && !room_send(bridge.joined, peer, frame, length))
			bridge.out_directed++;
		else
			room_send_all(bridge.joined, frame, length);
		bridge.out++;
	}
	bridge.running = 0;
}

static void on_frame(void *context, uint64_t peer, const uint8_t *data, size_t bytes)
{
	(void)context;
	if (!link_frame(data, (uint32_t)bytes) || !bridge.inject)
		return;
	// Whoever a hardware address was last heard from gets the frames sent to it.
	plat_lock(bridge.mutex);
	int slot = -1;
	for (int i = 0; i < bridge.mac_count && slot < 0; i++)
		if (!memcmp(bridge.macs[i].mac, data + 6, 6))
			slot = i;
	if (slot < 0 && bridge.mac_count < MACS)
		slot = bridge.mac_count++;
	if (slot >= 0) {
		memcpy(bridge.macs[slot].mac, data + 6, 6);
		bridge.macs[slot].peer = peer;
	}
	plat_unlock(bridge.mutex);
	uint8_t frame[FRAME_BYTES];
	memcpy(frame, data, bytes);
	if (bridge.inject(CALLER_TITLE, frame, (uint32_t)bytes) == 0)
		__sync_fetch_and_add(&bridge.in, 1);
	else
		__sync_fetch_and_add(&bridge.refused, 1);
}

static void on_connected(void *context, uint64_t peer, const char *path)
{
	(void)context;
	(void)peer;
	(void)path;
}

static void on_gone(void *context, uint64_t peer, const char *reason)
{
	(void)context;
	(void)reason;
	plat_lock(bridge.mutex);
	for (int i = 0; i < bridge.mac_count; i++)
		if (bridge.macs[i].peer == peer)
			bridge.macs[i--] = bridge.macs[--bridge.mac_count];
	plat_unlock(bridge.mutex);
}

static void bridge_start(room *joined)
{
	bridge.joined = joined;
	bridge.mac_count = 0;
	bridge.stop = 0;
	bridge.running = 1;
	if (plat_thread(sender, NULL))
		bridge.running = 0;
	HANDLE xam = 0;
	void *set = NULL, *inject = NULL;
	if (XexGetModuleHandle("xam.xex", &xam) == 0 && NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_SET_CALLBACKS, &set)) &&
		NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_RECV, &inject)) && set && inject) {
		bridge.inject = (FrameCall)inject;
		bridge.set_callbacks = (SetCallbacksCall)set;
		const int32_t status = bridge.set_callbacks(CALLER_SYSTEM, (void *)on_transmit, (void *)on_receive, &bridge, 0);
		bridge.registered = status == 0;
		plat_log("main: frame callbacks: 0x%08X", (unsigned)status);
	} else {
		plat_log("main: no frame calls in xam; the room carries nothing");
	}
}

static void bridge_stop(void)
{
	if (bridge.registered) {
		(void)bridge.set_callbacks(CALLER_SYSTEM, NULL, NULL, NULL, 0);
		bridge.registered = 0;
		plat_sleep(500); // Lets a callback already running finish.
	}
	bridge.stop = 1;
	for (uint32_t waited = 0; bridge.running && waited < 50; waited++)
		plat_sleep(100);
}

static void report(room *joined)
{
	uint32_t base, bytes, used, peak, failed;
	plat_xenon_memory(&base, &bytes, &used, &peak, &failed);
	plat_log("main: room %s, relays up %d, peers %d; frames out %u (%u to one peer), in %u, dropped %u, refused %u; "
		"memory at 0x%08X: %u of %u bytes in use, peak %u, %u refused; threads %u+%u; clock %u",
		joined ? "joined" : "none", joined ? room_relays_up(joined) : 0, joined ? room_connected(joined) : 0,
		(unsigned)bridge.out, (unsigned)bridge.out_directed, (unsigned)bridge.in, (unsigned)bridge.dropped,
		(unsigned)bridge.refused, (unsigned)base, (unsigned)used, (unsigned)bytes, (unsigned)peak, (unsigned)failed,
		(unsigned)plat_xenon_threads(), (unsigned)juice_shim_threads(), (unsigned)plat_unix_time());
}

// --- Settings: silta360.ini beside the plugin, "room=NAME" for the room to be in. ---

static char settings_path[280];
static char room_name[80];
static room *joined;

// The plugin's folder, from the name the kernel loaded it under (16-bit characters).
static void settings_locate(HANDLE module)
{
	static const char FILE_NAME[] = "silta360.ini";
	const LDR_DATA_TABLE_ENTRY *const entry = (const LDR_DATA_TABLE_ENTRY *)(uintptr_t)module;
	const uint32_t units = (entry->full_dll_name[0] >> 16) / 2;
	const uint16_t *const name = (const uint16_t *)(uintptr_t)entry->full_dll_name[1];
	uint32_t folder = 0;
	for (uint32_t i = 0; name && i < units; i++)
		if (name[i] == '\\')
			folder = i + 1;
	if (!folder || folder + sizeof FILE_NAME > sizeof settings_path)
		return;
	for (uint32_t i = 0; i < folder; i++)
		settings_path[i] = (char)name[i];
	memcpy(settings_path + folder, FILE_NAME, sizeof FILE_NAME);
}

static void settings_load(void)
{
	static char text[512];
	if (!settings_path[0] || plat_xenon_read_file(settings_path, text, sizeof text) < 0)
		return;
	for (char *line = text; line && *line;) {
		char *end = line;
		while (*end && *end != '\n' && *end != '\r')
			end++;
		const char last = *end;
		*end = 0;
		if (!strncmp(line, "room=", 5) && strlen(line + 5) < sizeof room_name)
			strcpy(room_name, line + 5);
		line = last ? end + 1 : NULL;
	}
}

static void settings_save(void)
{
	static char text[100];
	if (!settings_path[0])
		return;
	strcpy(text, "room=");
	strcpy(text + 5, room_name);
	strcpy(text + strlen(text), "\r\n");
	if (plat_xenon_write_file(settings_path, text, (uint32_t)strlen(text)))
		plat_log("main: settings not written to %s", settings_path);
}

static void join(void)
{
	if (joined || !room_name[0])
		return;
	room_config config = { 0 };
	config.secret = (const uint8_t *)room_name;
	config.secret_bytes = strlen(room_name);
	config.relays = relays;
	config.relay_count = 3;
	config.stun_host = "stun.cloudflare.com";
	config.stun_port = 3478;
	config.frame = on_frame;
	config.connected = on_connected;
	config.gone = on_gone;
	joined = room_join(&config);
	plat_log("main: join: %s", joined ? "ok" : "FAILED");
	if (joined)
		bridge_start(joined);
}

static void leave(void)
{
	if (!joined)
		return;
	bridge_stop();
	room_leave(joined);
	joined = NULL;
	plat_log("main: left the room");
}

static volatile int control_done;

// The command loop, on a thread of its own: plugin_main's thread is on hardware thread 2, which gets no time while a
// system dialog waits for the player (a title update prompt as a game starts, for one).
static void control_run(void *context)
{
	(void)context;
	// Loaded from a launcher's slot, the plugin starts before the system's network does: wait for it.
	int32_t control = -1, bound = -1;
	const uint32_t on = 1;
	const ADDRESS any = { 2, CONTROL_PORT, 0, { 0 } };
	for (uint32_t tries = 0; bound != 0; tries++) {
		if (tries)
			plat_sleep(2000);
		if (tries < 5 || tries % 30 == 0)
			plat_log("main: opening the control socket, try %u, at %u ms", (unsigned)tries, (unsigned)plat_ms());
		control = NetDll_socket(CALLER_SYSTEM, 2, 2, 17);
		if (control < 0)
			continue;
		(void)NetDll_setsockopt(CALLER_SYSTEM, control, 0xFFFF, 0x5801, &on, sizeof on);
		bound = NetDll_bind(CALLER_SYSTEM, control, &any, sizeof any);
		if (bound != 0) {
			(void)NetDll_closesocket(CALLER_SYSTEM, control);
			control = -1;
		}
	}
	plat_xenon_log_socket();
	plat_log("main: control socket %d, bound: %d", (int)control, (int)bound);

	settings_load();
	plat_log("main: settings %s, room %s", settings_path[0] ? settings_path : "nowhere", room_name[0] ? "set" : "none");
	uint64_t clock_try_ms = 0;
	int clock_set = 0;
	for (int running = control >= 0 && bound == 0; running;) {
		// The network may not be up yet when the plugin loads as the console starts.
		if (!clock_set && plat_ms() >= clock_try_ms) {
			plat_log("main: asking for the time, at %u ms", (unsigned)plat_ms());
			const int64_t before = plat_unix_time();
			clock_set = !plat_xenon_sntp("time.cloudflare.com", 2000);
			clock_try_ms = plat_ms() + 20000;
			if (clock_set)
				plat_log("main: clock set from the network, it was %d s off", (int)(before - plat_unix_time()));
			// The kept room, once the clock was asked for: with a clock that is off the room stays empty.
			join();
		}
		WSA_FD_SET readable = { 1, { control } };
		const WSA_TIMEVAL limit = { 1, 0 };
		if (NetDll_select(CALLER_SYSTEM, 0, &readable, NULL, NULL, &limit) <= 0)
			continue;
		char command[100];
		const int32_t got = NetDll_recvfrom(CALLER_SYSTEM, control, command, sizeof command - 1, 0, NULL, NULL);
		if (got <= 0)
			continue;
		command[got] = 0;
		while (got && (command[strlen(command) - 1] == '\n' || command[strlen(command) - 1] == '\r'))
			command[strlen(command) - 1] = 0;
		plat_log("main: command %s", command);
		if (command[0] == 'q')
			running = 0;
		if (command[0] == 's')
			report(joined);
		if (command[0] == 'd') {
			plat_xenon_log_file(0);
			ice_set_debug(1);
		}
		if (command[0] == 't') {
			const uint64_t start = plat_ms();
			ws *socket = ws_open(relays[0], 15000);
			plat_log("main: %s: %s after %u ms", relays[0], socket ? ws_suite(socket) : "FAILED",
				(unsigned)(plat_ms() - start));
			if (socket)
				ws_close(socket);
			report(joined);
		}
		// A room set by command is kept: the plugin is in it again after the console restarts.
		if (command[0] == 'j' && command[1] == ' ' && !joined && strlen(command + 2) < sizeof room_name) {
			strcpy(room_name, command + 2);
			settings_save();
			join();
		}
		if (command[0] == 'l') {
			room_name[0] = 0;
			settings_save();
		}
		if (command[0] == 'l' || command[0] == 'q')
			leave();
	}
	if (control >= 0)
		(void)NetDll_closesocket(CALLER_SYSTEM, control);
	control_done = 1;
}

void plugin_main(HANDLE module)
{
	settings_locate(module);
#ifdef LOG_FILE
	xsdk_plugin_log_open(LOG_FILE);
#else
	plat_xenon_log_file(0);
#endif
	xsdk_plugin_log("main: loaded");
	if (plat_xenon_start(ARENA_BYTES, LOG_ADDRESS, LOG_PORT)) {
		xsdk_plugin_log("main: no memory for the plugin; leaving");
		return;
	}
	plat_log("main: started, kernel %u.%u.%u.%u, clock %u", XboxKrnlVersion->major, XboxKrnlVersion->minor,
		XboxKrnlVersion->build, XboxKrnlVersion->qfe, (unsigned)plat_unix_time());
	const int roots = ws_set_roots(link_roots, sizeof link_roots);
	plat_log("main: built-in roots: %s", roots ? "NONE PARSED" : "parsed");
	bridge.mutex = plat_mutex_new();
	report(NULL);

	if (plat_thread(control_run, NULL))
		control_done = 1;
	while (!control_done)
		plat_sleep(200);
	// Returning unloads the image: every thread of ours must be out of it first.
	for (uint32_t waited = 0; (plat_xenon_threads() || juice_shim_threads()) && waited < 100; waited++)
		plat_sleep(100);
	report(NULL);
	const uint32_t left = plat_xenon_threads() + juice_shim_threads();
	plat_log("main: leaving, %u thread(s) still running", (unsigned)left);
	plat_xenon_stop();
	if (!left)
		plat_xenon_release();
	// A thread still inside the image would crash the console once it is unloaded, so then it stays.
	while (left)
		plat_sleep(60000);
}
