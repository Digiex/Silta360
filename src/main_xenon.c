// silta360.xex: the room code as an Xbox 360 system plugin. Apps on the console command it through its control
// table (control.h); a build with SILTA_DEV_PORT also takes the commands on that UDP port, one per datagram.
// A build with LOG_ADDRESS also sends every log line to that address (UDP port 4701), and one with LOG_FILE
// writes them to that file:
//   j ROOM   join the room ROOM, and keep it        l   leave it, and forget it        s   state and memory
//   a 1 / a 0   automatic lobbies on / off, kept   t   TLS to the first relay alone   q   leave and unload
// While in a room it carries the console's System Link frames: those the console sends go to the room's peers, and
// the peers' frames are handed to the console's network stack as received.
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/plugin.h"

#include "plat.h"
#include "control.h"
#include "host.h"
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
	volatile uint32_t link_seen; // System Link frames the console sent, in a room or not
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
	bridge.link_seen++;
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

// The network stack's frame callbacks: one module at a time can hold them, so they are taken only while needed.
static void callbacks(int on)
{
	if (!on) {
		if (bridge.registered) {
			(void)bridge.set_callbacks(CALLER_SYSTEM, NULL, NULL, NULL, 0);
			bridge.registered = 0;
			plat_sleep(500); // Lets a callback already running finish.
			plat_log("main: frame callbacks given up");
		}
		return;
	}
	if (bridge.registered)
		return;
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

static void bridge_start(room *joined)
{
	bridge.joined = joined;
	bridge.mac_count = 0;
	bridge.stop = 0;
	bridge.running = 1;
	if (plat_thread(sender, NULL))
		bridge.running = 0;
	callbacks(1);
}

static void bridge_stop(void)
{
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
static char room_name[SILTA_ROOM_NAME_BYTES]; // the kept room, which the player chose
static uint32_t automatic; // join a lobby of the running game by itself; off unless the player turned it on
static room *joined;
static uint32_t in_lobby, lobby_title;
static uint32_t lobby_listening; // in the lobby's room without the others knowing, waiting for a reason to join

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
		if (!strncmp(line, "auto=", 5))
			automatic = line[5] == '1';
		line = last ? end + 1 : NULL;
	}
}

static void settings_save(void)
{
	static char text[SILTA_ROOM_NAME_BYTES + 32];
	if (!settings_path[0])
		return;
	strcpy(text, "room=");
	strcpy(text + 5, room_name);
	strcpy(text + strlen(text), automatic ? "\r\nauto=1\r\n" : "\r\nauto=0\r\n");
	if (plat_xenon_write_file(settings_path, text, (uint32_t)strlen(text)))
		plat_log("main: settings not written to %s", settings_path);
}

// A room's name is its secret: everyone who gives the same name is in the same room.
static void join_room(const char *name, uint32_t lobby, int listen)
{
	if (joined || !name[0])
		return;
	room_config config = { 0 };
	config.secret = (const uint8_t *)name;
	config.secret_bytes = strlen(name);
	config.relays = relays;
	config.relay_count = 3;
	config.stun_host = "stun.cloudflare.com";
	config.stun_port = 3478;
	config.frame = on_frame;
	config.connected = on_connected;
	config.gone = on_gone;
	config.listen = listen;
	// One id while the plugin is loaded: see room.h.
	static uint64_t own_id;
	while (!own_id)
		plat_random(&own_id, sizeof own_id);
	config.self = own_id;
	joined = room_join(&config);
	in_lobby = joined && lobby;
	lobby_listening = joined && listen;
	plat_log("main: join%s: %s", listen ? " (lobby, listening)" : lobby ? " (lobby)" : "", joined ? "ok" : "FAILED");
	if (joined)
		bridge_start(joined);
}

static void join(void)
{
	join_room(room_name, 0, 0);
}

static void leave(void)
{
	if (!joined)
		return;
	bridge_stop();
	room_leave(joined);
	joined = NULL;
	in_lobby = lobby_listening = 0;
	if (!automatic)
		callbacks(0);
	plat_log("main: left the room");
}

// --- Automatic lobbies: one room per game, joined when the game uses System Link and no room was chosen. ---

static uint32_t running_title(void)
{
	enum { ORDINAL_CURRENT_TITLE = 0x1CF, DASHBOARD = 0xFFFE07D1 };
	static uint32_t (*call)(void);
	HANDLE xam = 0;
	void *address = NULL;
	if (!call && XexGetModuleHandle("xam.xex", &xam) == 0 &&
		NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_CURRENT_TITLE, &address)))
		call = (uint32_t (*)(void))address;
	const uint32_t title = call ? call() : 0;
	return title == DASHBOARD ? 0 : title;
}

// The lobby's name is public by design: anyone, on any software that speaks the room protocol, who names the same
// room is in it.
static void lobby_name(uint32_t title, char *out)
{
	static const char PREFIX[] = "Silta360 lobby ", HEX[] = "0123456789ABCDEF";
	memcpy(out, PREFIX, sizeof PREFIX - 1);
	for (int i = 0; i < 8; i++)
		out[sizeof PREFIX - 1 + i] = HEX[title >> (28 - 4 * i) & 15];
	out[sizeof PREFIX - 1 + 8] = 0;
}

// With automatic lobbies on and no room chosen, the plugin listens in the running game's lobby without joining:
// it connects to the relays but says nothing. It joins when the console sends System Link traffic (a search), or
// when the game here hosts and someone else announces themselves, because a console that hosts sends nothing
// until a search reaches it. It goes back to listening after two minutes without traffic of its own.
// Where the plugin cannot tell that a game hosts (host.h), it joins for anyone who announces; a console that
// joined so and never sent anything was not hosting, and then ignores others for a while.
static void lobby_tick(void)
{
	enum { IDLE_MS = 120000, DEAF_MS = 600000 };
	static uint32_t seen, sent_at_join, title_before;
	static uint64_t seen_ms, deaf_until_ms;
	static int watch_tried, hosting_before;
	static host_counts calls_before;
	if (!automatic || room_name[0]) {
		if (in_lobby)
			leave();
		if (!joined)
			callbacks(0);
		return;
	}
	callbacks(1); // To see the game's first System Link frame.
	if (!watch_tried) {
		watch_tried = 1;
		const int failed = host_watch_start();
		plat_log("main: telling hosts apart: %s", !failed ? "yes" : failed == 1 ? "no, the system calls cannot be watched"
			: "no, the system's code cannot be written");
	}
	const uint64_t now = plat_ms();
	const uint32_t count = bridge.link_seen, title = running_title();
	if (title != title_before) {
		title_before = title;
		host_forget();
	}
	const int hosting = host_hosting();
	const host_counts calls = host_seen();
	if (hosting != hosting_before || calls.made != calls_before.made || calls.registered != calls_before.registered ||
		calls.unregistered != calls_before.unregistered) {
		plat_log("main: session keys: made %u, registered %u, unregistered %u; %s", (unsigned)calls.made,
			(unsigned)calls.registered, (unsigned)calls.unregistered, hosting ? "hosting" : "not hosting");
		hosting_before = hosting;
		calls_before = calls;
	}
	const int fresh = count != seen;
	if (fresh) {
		seen = count;
		seen_ms = now;
	}
	if (joined && in_lobby && title != lobby_title) {
		plat_log("main: lobby of %08X: the game ended", (unsigned)lobby_title);
		leave();
	}
	if (!joined && title) {
		char name[32];
		lobby_name(title, name);
		lobby_title = title;
		join_room(name, 1, 1);
		return;
	}
	if (!joined || !in_lobby)
		return;
	if (lobby_listening) {
		const int heard = room_heard(joined) && (host_watching() ? hosting : now >= deaf_until_ms);
		if (fresh || heard) {
			plat_log("main: lobby of %08X: joining, %s", (unsigned)title, fresh ? "the game uses System Link"
				: hosting ? "the game hosts and someone is looking for players" : "someone is looking for players");
			lobby_listening = 0;
			sent_at_join = fresh ? count - 1 : count;
			seen_ms = now;
			room_activate(joined);
		}
	} else if (now - seen_ms > IDLE_MS) {
		// Leaving says bye; the next tick listens again.
		const int sent_nothing = count == sent_at_join;
		plat_log("main: lobby of %08X: idle%s", (unsigned)lobby_title, sent_nothing ? ", and this console sent nothing" : "");
		if (sent_nothing)
			deaf_until_ms = now + DEAF_MS;
		leave();
	}
}

static volatile int control_done;

// --- Control from apps on this console (control.h). Called on the app's threads: memory of ours only. ---

static volatile uint32_t request_state; // 0 free, 1 being written, 2 waiting for the plugin's thread
static char request_text[SILTA_REQUEST_BYTES];
static volatile uint32_t state_sequence; // odd while the plugin's thread writes state_now
static silta_state_t state_now;
static int clock_set;

static int32_t control_request(const char *command)
{
	if (!command || !command[0] || strlen(command) >= sizeof request_text)
		return SILTA_REQUEST_BAD;
	// Apps choose rooms; unloading and the test commands are for development builds' network port.
	if (command[0] != 'j' && command[0] != 'l' && command[0] != 'a')
		return SILTA_REQUEST_BAD;
	if (!__sync_bool_compare_and_swap(&request_state, 0, 1))
		return SILTA_REQUEST_BUSY;
	strcpy(request_text, command);
	__sync_synchronize();
	request_state = 2;
	return 0;
}

static int32_t control_state(silta_state_t *out, uint32_t bytes)
{
	if (!out || bytes < sizeof *out)
		return SILTA_REQUEST_BAD;
	for (;;) {
		const uint32_t before = state_sequence;
		if (!(before & 1)) {
			*out = state_now;
			__sync_synchronize();
			if (state_sequence == before)
				return 0;
		}
	}
}

silta_control_table silta_control = { SILTA_CONTROL_MAGIC, 0, SILTA_CONTROL_VERSION, control_request,
	control_state };

static void state_publish(void)
{
	silta_state_t next = { 0 };
	next.bytes = sizeof next;
	next.in_room = joined != NULL && !lobby_listening;
	next.relays_up = joined ? (uint32_t)room_relays_up(joined) : 0;
	next.relays = sizeof relays / sizeof relays[0];
	next.peers = joined ? (uint32_t)room_connected(joined) : 0;
	next.frames_out = bridge.out;
	next.frames_in = bridge.in;
	next.frames_dropped = bridge.dropped;
	next.clock_from_network = (uint32_t)clock_set;
	next.unix_time = (uint32_t)plat_unix_time();
	next.automatic = automatic;
	next.in_lobby = in_lobby && !lobby_listening;
	next.title_id = running_title();
	strcpy(next.room, room_name);
	next.host_watch = (uint32_t)host_watching();
	next.hosting = (uint32_t)host_hosting();
	state_sequence++;
	__sync_synchronize();
	state_now = next;
	__sync_synchronize();
	state_sequence++;
}

// One command, from an app or from the development port. 0 for the one that unloads the plugin.
static int execute(const char *command)
{
	plat_log("main: command %s", command[0] == 'j' ? "j" : command);
	if (command[0] == 'q') {
		// Unloading with a system function still pointing here would crash the console at its next call.
		if (host_watch_stop()) {
			plat_log("main: staying: other software has changed the watched system calls since");
			return 1;
		}
		leave();
		return 0;
	}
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
	// A room set by command is kept: the plugin is in it again after the console restarts. Joining while in a
	// room moves to the new one.
	if (command[0] == 'j' && command[1] == ' ' && command[2] && strlen(command + 2) < sizeof room_name) {
		if (joined && (in_lobby || strcmp(room_name, command + 2)))
			leave();
		strcpy(room_name, command + 2);
		settings_save();
		join();
	}
	// Automatic lobbies on or off, kept.
	if (command[0] == 'a' && command[1] == ' ') {
		automatic = command[2] == '1';
		settings_save();
	}
	if (command[0] == 'l') {
		room_name[0] = 0;
		settings_save();
		leave();
	}
	return 1;
}

#ifdef SILTA_DEV_PORT
// Development builds also take the commands from the network, one per datagram: anyone on the network can send
// them, so no release build has this.
static int32_t dev_socket = -1;

static void dev_open(void)
{
	const uint32_t on = 1;
	const ADDRESS any = { 2, SILTA_DEV_PORT, 0, { 0 } };
	const int32_t handle = NetDll_socket(CALLER_SYSTEM, 2, 2, 17);
	if (handle < 0)
		return;
	(void)NetDll_setsockopt(CALLER_SYSTEM, handle, 0xFFFF, 0x5801, &on, sizeof on);
	if (NetDll_bind(CALLER_SYSTEM, handle, &any, sizeof any) != 0) {
		(void)NetDll_closesocket(CALLER_SYSTEM, handle);
		return;
	}
	dev_socket = handle;
	plat_xenon_log_socket();
	plat_log("main: development port %d open", SILTA_DEV_PORT);
}

// Waits up to wait_ms for a command; 1 with one in command.
static int dev_command(char *command, uint32_t bytes, uint32_t wait_ms)
{
	WSA_FD_SET readable = { 1, { dev_socket } };
	const WSA_TIMEVAL limit = { 0, (int32_t)wait_ms * 1000 };
	if (NetDll_select(CALLER_SYSTEM, 0, &readable, NULL, NULL, &limit) <= 0)
		return 0;
	int32_t got = NetDll_recvfrom(CALLER_SYSTEM, dev_socket, command, bytes - 1, 0, NULL, NULL);
	if (got <= 0)
		return 0;
	while (got && (command[got - 1] == '\n' || command[got - 1] == '\r'))
		got--;
	command[got] = 0;
	return got > 0;
}
#endif

// The command loop, on a thread of its own: plugin_main's thread is on hardware thread 2, which gets no time while a
// system dialog waits for the player (a title update prompt as a game starts, for one).
static void control_run(void *context)
{
	enum { TICK_MS = 200, CLOCK_SOON_MS = 3000, CLOCK_LATER_MS = 20000, CLOCK_SOON_TRIES = 20, JOIN_WITHOUT_CLOCK_TRIES = 3 };
	(void)context;
	settings_load();
	plat_log("main: settings %s, room %s", settings_path[0] ? settings_path : "nowhere", room_name[0] ? "set" : "none");
	uint64_t clock_try_ms = 0;
	uint32_t clock_tries = 0;
	int started = 0;
	for (int running = 1; running;) {
		char command[SILTA_REQUEST_BYTES];
		int have = 0;
		plat_xenon_log_socket();
#ifdef SILTA_DEV_PORT
		if (dev_socket < 0)
			dev_open();
		if (dev_socket >= 0)
			have = dev_command(command, sizeof command, TICK_MS);
		else
#endif
			plat_sleep(TICK_MS);
		// Loaded from a launcher's slot, the plugin starts before the network does, so this is tried until it
		// works. The kept room is joined once the time is known: with a clock that is off the room stays empty.
		// Where the time can't be had, the console's own clock has to do.
		if (!clock_set && plat_ms() >= clock_try_ms) {
			const int64_t before = plat_unix_time();
			clock_set = !plat_xenon_sntp("time.cloudflare.com", 2000);
			clock_try_ms = plat_ms() + (++clock_tries < CLOCK_SOON_TRIES ? CLOCK_SOON_MS : CLOCK_LATER_MS);
			if (clock_set)
				plat_log("main: clock set from the network after %u tries, it was %d s off", (unsigned)clock_tries,
					(int)(before - plat_unix_time()));
			if (!started && (clock_set || clock_tries >= JOIN_WITHOUT_CLOCK_TRIES)) {
				started = 1;
				join();
			}
		}
		if (have)
			running = execute(command);
		if (running && request_state == 2) {
			strcpy(command, request_text);
			__sync_synchronize();
			request_state = 0;
			running = execute(command);
		}
		if (running && started)
			lobby_tick();
		state_publish();
	}
	callbacks(0);
#ifdef SILTA_DEV_PORT
	if (dev_socket >= 0)
		(void)NetDll_closesocket(CALLER_SYSTEM, dev_socket);
#endif
	control_done = 1;
}

void plugin_main(HANDLE module)
{
	settings_locate(module);
	silta_control.self = (uint32_t)(uintptr_t)&silta_control;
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
	// Returning unloads the image. Any system function still pointing into it (host.h) must be let go first, or a
	// later call would jump into freed memory. This is the clean path; a title that is force-replaced while the
	// plugin is loaded into it, rather than loaded to persist, is why host-watching is for the persistent slot.
	if (host_watch_stop())
		plat_log("main: leaving with watched system calls still hooked: other software changed them");
	// Every thread of ours must be out of the image too.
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
