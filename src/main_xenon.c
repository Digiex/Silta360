// silta360.xex: the room code as an Xbox 360 system plugin. Apps on the console command it through its control
// table (control.h); a build with SILTA_DEV_PORT also takes the commands on that UDP port, one per datagram.
// A build with LOG_ADDRESS also sends every log line to that address (UDP port 4701), and one with LOG_FILE
// writes them to that file:
//   j ROOM   join the room ROOM, and keep it        l   leave it, and forget it        s   state and memory
//   E 1 / E 0   original Xbox games carried or left alone (before the game starts)   F PATH   the game id in that executable
//   m   (development) the menu, as if the Guide button had been pressed twice
//   a 1 / a 0   automatic lobbies on / off, kept   t   TLS to the first relay alone   q   leave and unload
//   r URL   add a relay to use in place of the built-in ones, kept        r   the built-in relays again
//   n 1 / n 0   pop-up notifications on / off, kept        m 1 / m 0   the menu behind the Guide button pressed twice, kept
//   v ROOM   join a room for a visit: not kept, and a game's lobby is left when that game ends
//   b   read the public directory of hosted games for the next 90 seconds
// While in a room it carries the console's System Link frames: those the console sends go to the room's peers, and
// the peers' frames are handed to the console's network stack as received.
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/plugin.h"

#include "plat.h"
#include "ask.h"
#include "control.h"
#include "hook.h"
#include "host.h"
#include "directory.h"
#include "nostr.h"
#include "room.h"
#include "ping.h"
#include "texts.h"
#include "update.h"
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
	ARENA_BYTES = 2 * 1024 * 1024, // The most the plugin's memory may grow to; it takes what it uses.
	ORDINAL_SET_CALLBACKS = 109,
	ORDINAL_XMIT = 110,
	ORDINAL_TITLE_ENDING = 0x1BC,
	ORDINAL_RECV = 111,
	FRAME_BYTES = 1514,
	SLOTS = 64,
	MACS = 32,
};

#ifdef SILTA_DEV_PORT
// Development: a made-up title id for the running game and a made-up answer to "does the game host", so that the
// lobby logic can be driven on a console without a second machine or a pad.
static int dev_hosting = -1;
static uint32_t dev_title;
#define host_hosting() (dev_hosting >= 0 ? dev_hosting : host_hosting())
#define host_watching() (dev_hosting >= 0 ? 1 : host_watching())
#endif

typedef int32_t (*SetCallbacksCall)(uint32_t caller, void *transmit, void *receive, void *context, uint32_t unknown);
typedef int32_t (*FrameCall)(uint32_t caller, void *frame, uint32_t length);

typedef struct {
	uint16_t family;
	uint16_t port;
	uint32_t address;
	uint8_t zero[8];
} ADDRESS;

static const char *const default_relays[] = { "wss://nos.lol", "wss://relay.nostr.net", "wss://relay.snort.social" };
// The player's own relays, from the settings; none: the built-in ones.
static char own_relay[SILTA_RELAYS][SILTA_RELAY_BYTES];
static const char *own_relays[SILTA_RELAYS];
static int own_relay_count;

static const char *const *relays_in_use(int *count)
{
	if (own_relay_count) {
		*count = own_relay_count;
		return own_relays;
	}
	*count = (int)(sizeof default_relays / sizeof default_relays[0]);
	return default_relays;
}

static int relay_add(const char *url)
{
	if (own_relay_count >= SILTA_RELAYS || strncmp(url, "wss://", 6) || !url[6] || strlen(url) >= SILTA_RELAY_BYTES)
		return -1;
	for (int i = 0; i < own_relay_count; i++)
		if (!strcmp(own_relay[i], url))
			return 0;
	strcpy(own_relay[own_relay_count], url);
	own_relays[own_relay_count] = own_relay[own_relay_count];
	own_relay_count++;
	return 0;
}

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

// An original Xbox game runs in the console's emulator, which asks the system for the frame callbacks for the
// game's network card. One module can hold them and the plugin needs them too, so the plugin keeps them, answers
// the emulator's request itself and passes the game's frames on in both directions. For that it watches the two
// system calls the emulator makes: the one that asks for the callbacks and the one that sends a frame.
typedef uint32_t (*ReceiveCall)(void *context, uint8_t *frame, uint32_t length);

static struct {
	hook set, xmit;
	int watched;
	// 0: the callbacks are left to the emulator and the plugin carries nothing while its game runs ("xbox=0" in
	// the settings).
	volatile uint32_t carry;
	// The emulator holds the callbacks itself: it asked while the plugin had nothing to carry its game into.
	volatile uint32_t own;
	void *volatile own_receive, *volatile own_context, *volatile own_transmit; // what it registered then, for taking over later
	volatile uint32_t own_unknown;
	uint32_t own_begins[4]; // how its receive function started then
	volatile ReceiveCall receive; // the emulator's, while it believes it holds the callbacks
	void *volatile context;
	uint32_t begins[4]; // how that function starts, to know it is still there
	uint32_t (*ending)(void); // the system's answer to "is the running title being closed"
	volatile uint32_t asked, let_go, ended, to_game, taken, sent, repeated, title, version;
	uint32_t read_for;   // the request (asked) whose game was looked up in its executable
	char name[64];       // the game's name from its executable, UTF-8, "" for none
	// The player chose "Create a lobby" for the running game. Such a game makes none of the system calls a host
	// is told by, so this choice stands for them.
	int hosts;
	uint64_t since_ms;     // when the emulator was first seen running
	uint32_t asked_before; // the requests counted by then
} emulator = { .carry = 1 };

// The emulator's receive function takes its own lock, so it can be called from the plugin's threads as well as
// from the network stack. The game is gone with its title; the function is called only while it is still what
// it was.
static uint32_t to_game(uint8_t *frame, uint32_t length)
{
	const ReceiveCall receive = emulator.receive;
	// A title that is being closed takes its functions with it, and the system, which believes the callbacks
	// are the plugin's alone, does not take them back as it would the emulator's own.
	if (receive && emulator.ending && emulator.ending()) {
		emulator.receive = NULL;
		emulator.ended++;
		return 0;
	}
	if (!receive || !MmIsAddressValid((const void *)(uintptr_t)receive) ||
		memcmp((const void *)(uintptr_t)receive, emulator.begins, sizeof emulator.begins))
		return 0;
	emulator.to_game++;
	const uint32_t taken = receive(emulator.context, frame, length);
	if (taken)
		emulator.taken++;
	return taken;
}

// A frame for the thread that sends into the room.
static void queue(const uint8_t *frame, uint32_t length)
{
	const uint32_t index = __sync_fetch_and_add(&bridge.next, 1) % SLOTS;
	bridge.slot[index].length = 0;
	for (uint32_t i = 0; i < length; i++)
		bridge.slot[index].bytes[i] = frame[i];
	bridge.slot[index].length = length;
}

// A System Link frame the console sent: copied for the thread that sends it into the room.
static void carry(const uint8_t *frame, uint32_t length)
{
	bridge.link_seen++;
	queue(frame, length);
}

// An original Xbox game's latest frame to everyone, which is its search for matches, kept to be sent again
// (search_tick). Written inside the emulator's send call, read on the plugin's thread: sequence is odd meanwhile.
static struct {
	volatile uint32_t sequence, length;
	volatile uint64_t at_ms, directed_ms; // when it was sent, and when the game last sent a frame to one console
	uint8_t bytes[FRAME_BYTES];
} search;

static void search_keep(const uint8_t *frame, uint32_t length)
{
	if (!(frame[0] & 1)) {
		search.directed_ms = plat_ms();
		return;
	}
	search.sequence++;
	__sync_synchronize();
	memcpy(search.bytes, frame, length);
	search.length = length;
	search.at_ms = plat_ms();
	__sync_synchronize();
	search.sequence++;
}

static uint32_t on_transmit(void *context, uint8_t *frame, uint32_t length)
{
	if (!context || !frame || !link_frame(frame, length))
		return 0;
	carry(frame, length);
	return 0; // Not consumed: it also goes out on the wire.
}

// With a game in the emulator, two network stacks share the console's card: the game's and the console's own,
// which the plugin's connections run on. System Link frames are the game's. Address lookups and address
// assignment go to both. Everything else is the console's.
static uint32_t on_receive(void *context, uint8_t *frame, uint32_t length)
{
	(void)context;
	if (!emulator.receive || !frame || length < 42)
		return 0;
	if (link_frame(frame, length))
		return to_game(frame, length);
	const int arp = frame[12] == 0x08 && frame[13] == 0x06;
	const int ipv4 = frame[12] == 0x08 && frame[13] == 0x00 && (frame[14] & 0xF0) == 0x40;
	const uint32_t udp = 14 + (frame[14] & 15) * 4u;
	const int assign = ipv4 && frame[23] == 17 && udp + 4 <= length && frame[udp + 2] == 0 && frame[udp + 3] == 68;
	if (arp || assign)
		(void)to_game(frame, length);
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
	if (emulator.receive) {
		if (to_game(frame, (uint32_t)bytes))
			__sync_fetch_and_add(&bridge.in, 1);
		else
			__sync_fetch_and_add(&bridge.refused, 1);
		return;
	}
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

// The title id every build of the console's original Xbox emulator carries, and its launcher too.
enum { EMULATOR_TITLE = 0xFFFE07D2 };

static uint32_t xam_title(void)
{
	enum { ORDINAL_CURRENT_TITLE = 0x1CF };
	static uint32_t (*call)(void);
	HANDLE xam = 0;
	void *address = NULL;
	if (!call && XexGetModuleHandle("xam.xex", &xam) == 0 &&
		NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_CURRENT_TITLE, &address)))
		call = (uint32_t (*)(void))address;
	return call ? call() : 0;
}

// The title id in the running executable's own header, 0 where it can't be read.
static uint32_t executable_title(void)
{
	enum { HEADER_BASE = 0x58, COUNT = 0x14, ENTRIES = 0x18, EXECUTION_INFO = 0x00040006, TITLE = 0x0C, MOST = 64 };
	if (!XexExecutableModuleHandle || !*XexExecutableModuleHandle)
		return 0;
	const uint8_t *const entry = (const uint8_t *)*XexExecutableModuleHandle;
	const uint8_t *const header = (const uint8_t *)(uintptr_t)(*(const uint32_t *)(entry + HEADER_BASE));
	if (!header || memcmp(header, "XEX2", 4))
		return 0;
	const uint32_t count = *(const uint32_t *)(header + COUNT);
	for (uint32_t i = 0; i < count && i < MOST; i++) {
		const uint32_t *const field = (const uint32_t *)(header + ENTRIES + 8 * i);
		if (field[0] == EXECUTION_INFO)
			return *(const uint32_t *)(header + field[1] + TITLE);
	}
	return 0;
}

// An original Xbox game runs. The emulator takes the frame callbacks for the game's network card and needs the
// console's network to itself, so the plugin holds nothing and carries nothing until the game is left.
// The emulator is two titles in a row, a launcher and then the emulator itself, and between them neither is
// there for a moment; so it counts as running for a while after it was last seen.
static int emulator_running(void)
{
	enum { LINGER_MS = 10000 };
	static uint64_t seen_ms;
	static int seen;
	const uint64_t now = plat_ms();
	if (xam_title() == EMULATOR_TITLE || executable_title() == EMULATOR_TITLE) {
		seen = 1;
		seen_ms = now;
	}
	return seen && now - seen_ms < LINGER_MS;
}

static int carrying_wanted(void);

// The emulator asks for the callbacks, or gives them back. The plugin holds the real ones for it.
static int32_t on_set_callbacks(uint32_t caller, void *transmit, void *receive, void *context, uint32_t unknown)
{
	const SetCallbacksCall original = (SetCallbacksCall)(uintptr_t)emulator.set.bridge;
	if (caller != CALLER_TITLE || !emulator.carry || !emulator_running())
		return original(caller, transmit, receive, context, unknown);
	// With automatic lobbies off and no room set there is nothing to carry the game into: the emulator gets the
	// callbacks as if the plugin were not there, and its game the whole network.
	if (emulator.own || (receive && !bridge.registered && !carrying_wanted())) {
		const int32_t status = original(caller, transmit, receive, context, unknown);
		emulator.own_receive = receive;
		emulator.own_context = context;
		emulator.own_transmit = transmit;
		emulator.own_unknown = unknown;
		if (receive)
			memcpy(emulator.own_begins, receive, sizeof emulator.own_begins);
		emulator.own = receive && status == 0;
		return status;
	}
	if (!receive) {
		emulator.receive = NULL;
		emulator.let_go++;
		return 0;
	}
	if (!bridge.registered) {
		if (original(CALLER_SYSTEM, (void *)on_transmit, (void *)on_receive, &bridge, 0) != 0)
			return original(caller, transmit, receive, context, unknown);
		bridge.registered = 1;
	}
	memcpy(emulator.begins, receive, sizeof emulator.begins);
	emulator.context = context;
	emulator.receive = (ReceiveCall)(uintptr_t)receive;
	emulator.asked++;
	return 0;
}

// The newer games name themselves in what they send to everyone: the game's id and its version stand 21 bytes
// before the end, in a message whose first word has only its lowest byte set.
static void game_named(const uint8_t *frame, uint32_t length)
{
	const uint32_t udp = 14 + (frame[14] & 15) * 4u;
	if (!(frame[0] & 1) || frame[23] != 17 || udp + 8 + 33 > length)
		return;
	const uint8_t *const data = frame + udp + 8, *const end = frame + length;
	if (data[1] || data[2] || data[3])
		return;
	const uint32_t id = (uint32_t)end[-21] | (uint32_t)end[-20] << 8 | (uint32_t)end[-19] << 16 | (uint32_t)end[-18] << 24;
	const uint8_t first = (uint8_t)(id >> 24), second = (uint8_t)(id >> 16);
	if (first < '0' || first > 'Z' || second < '0' || second > 'Z')
		return;
	if (emulator.title)
		return; // Known from the game's executable, or from an earlier frame.
	emulator.version = (uint32_t)end[-17] | (uint32_t)end[-16] << 8 | (uint32_t)end[-15] << 16 | (uint32_t)end[-14] << 24;
	emulator.title = id;
}

// The game's frames leave through this call and pass no callback.
static int32_t on_xmit(uint32_t caller, uint8_t *frame, uint32_t length, uint32_t fourth, uint32_t fifth)
{
	if (emulator.receive && caller == CALLER_TITLE && frame && link_frame(frame, length)) {
		emulator.sent++;
		game_named(frame, length);
		carry(frame, length);
		search_keep(frame, length);
	}
	return ((int32_t (*)(uint32_t, uint8_t *, uint32_t, uint32_t, uint32_t))(uintptr_t)emulator.xmit.bridge)(caller, frame,
		length, fourth, fifth);
}

static void emulator_watch_start(void)
{
	static int tried;
	if (tried || !emulator.carry)
		return;
	tried = 1;
	HANDLE xam = 0;
	void *set = NULL, *xmit = NULL;
	int failed = 1;
	if (XexGetModuleHandle("xam.xex", &xam) == 0 && NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_SET_CALLBACKS, &set)) &&
		NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_XMIT, &xmit)) && set && xmit) {
		failed = hook_install(&emulator.set, (uint32_t)(uintptr_t)set, (void *)on_set_callbacks,
			silta_hook_bridges + 5 * HOOK_BRIDGE_WORDS);
		if (!failed) {
			failed = hook_install(&emulator.xmit, (uint32_t)(uintptr_t)xmit, (void *)on_xmit,
				silta_hook_bridges + 6 * HOOK_BRIDGE_WORDS);
			if (failed)
				(void)hook_remove(&emulator.set);
		}
	}
	emulator.watched = !failed;
	void *ending = NULL;
	if (!failed && NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_TITLE_ENDING, &ending)))
		emulator.ending = (uint32_t (*)(void))ending;
	plat_log("main: original Xbox games: %s", failed ? "not carried, the system calls cannot be watched" : "watched");
	if (failed && set && xmit) {
		const uint32_t *const one = (const uint32_t *)set, *const two = (const uint32_t *)xmit;
		plat_log("main: (%d) the calls begin %08X %08X %08X %08X and %08X %08X %08X %08X", failed, (unsigned)one[0], (unsigned)one[1],
			(unsigned)one[2], (unsigned)one[3], (unsigned)two[0], (unsigned)two[1], (unsigned)two[2], (unsigned)two[3]);
	}
}

// 0 when the two calls are as they were.
static int emulator_watch_stop(void)
{
	if (!emulator.watched)
		return 0;
	emulator.receive = NULL;
	if (hook_remove(&emulator.xmit) | hook_remove(&emulator.set))
		return 1;
	emulator.watched = 0;
	return 0;
}

static int emulator_carried(void)
{
	return emulator.watched && emulator.carry;
}

// The network stack's frame callbacks: one module at a time can hold them, so they are taken only while needed.
static void callbacks(int on)
{
	if (on && emulator_running() && (!emulator_carried() || emulator.own))
		on = 0;
	if (emulator.own)
		return; // They are the emulator's.
	if (!on && (emulator.receive || (emulator_carried() && emulator_running())))
		return; // The game's network card depends on them, or is about to.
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

static room *joined;

// An original Xbox executable's own account of its game: the id, the version, and the name as UTF-8 where name
// is given. 0 for the id when the file is none or cannot be read.
static char xbox_head[4096]; // the start of the executable last read
static int32_t xbox_head_bytes;

// The executable last read was built with the network library or the online one, which holds it.
static int xbox_executable_networked(void)
{
	enum { BASE = 0x104, COUNT = 0x160, TABLE = 0x164, ENTRY = 16 };
	const uint8_t *const h = (const uint8_t *)xbox_head;
#define LE32(at) ((uint32_t)h[at] | (uint32_t)h[(at) + 1] << 8 | (uint32_t)h[(at) + 2] << 16 | (uint32_t)h[(at) + 3] << 24)
	if (xbox_head_bytes < 0x180)
		return 0;
	const uint32_t count = LE32(COUNT), at = LE32(TABLE) - LE32(BASE);
#undef LE32
	for (uint32_t i = 0; i < count && i < 64 && at + (i + 1) * ENTRY <= (uint32_t)xbox_head_bytes; i++) {
		const char *const library = xbox_head + at + i * ENTRY;
		if (!memcmp(library, "XNET", 4) || !memcmp(library, "XONLINE", 7))
			return 1;
	}
	return 0;
}

static uint32_t xbox_executable(const char *path, uint32_t *version, char *name, uint32_t name_bytes)
{
	enum { BASE = 0x104, CERTIFICATE = 0x118, ID = 8, NAME = 0x0C, NAME_UNITS = 40, VERSION = 0xAC, END = 0xB0 };
	char *const head = xbox_head;
	const int32_t got = xbox_head_bytes = plat_xenon_read_file(path, xbox_head, sizeof xbox_head);
	const uint8_t *const h = (const uint8_t *)head;
#define LE32(at) ((uint32_t)h[at] | (uint32_t)h[(at) + 1] << 8 | (uint32_t)h[(at) + 2] << 16 | (uint32_t)h[(at) + 3] << 24)
	if (name && name_bytes)
		name[0] = 0;
	*version = 0;
	if (got < 0x180 || memcmp(head, "XBEH", 4))
		return 0;
	const uint32_t at = LE32(CERTIFICATE) - LE32(BASE);
	if (at > (uint32_t)got || at + END > (uint32_t)got)
		return 0;
	*version = LE32(at + VERSION);
	uint32_t out = 0;
	for (uint32_t i = 0; name && i < NAME_UNITS && out + 4 < name_bytes; i++) {
		const uint32_t unit = (uint32_t)h[at + NAME + 2 * i] | (uint32_t)h[at + NAME + 2 * i + 1] << 8;
		if (!unit)
			break;
		if (unit < 0x80) {
			name[out++] = (char)unit;
		} else if (unit < 0x800) {
			name[out++] = (char)(0xC0 | unit >> 6);
			name[out++] = (char)(0x80 | (unit & 0x3F));
		} else if (unit < 0xD800 || unit > 0xDFFF) {
			name[out++] = (char)(0xE0 | unit >> 12);
			name[out++] = (char)(0x80 | (unit >> 6 & 0x3F));
			name[out++] = (char)(0x80 | (unit & 0x3F));
		}
		name[out] = 0;
	}
	return LE32(at + ID);
#undef LE32
}

// The emulator got the callbacks for itself, and now there is somewhere to carry its game: a private room is
// being entered, or automatic lobbies were turned on. The plugin takes the callbacks and stands in from here on,
// with what the emulator registered, as if it had been asked at the start. Until then the console's own network
// hears nothing, the plugin's connections included: that is how the emulator runs a game without the plugin.
static void emulator_take_over(void)
{
	void *const receive = emulator.own_receive;
	// Only while the emulator is the title that runs now, with the function it registered still what it was: a
	// moment after it was left, another title's registration would be given back in its place.
	if (!emulator.own || !receive || (xam_title() != EMULATOR_TITLE && executable_title() != EMULATOR_TITLE) ||
		!MmIsAddressValid(receive) || memcmp(receive, emulator.own_begins, sizeof emulator.own_begins))
		return;
	const SetCallbacksCall original = (SetCallbacksCall)(uintptr_t)emulator.set.bridge;
	const uint32_t let_go = emulator.let_go;
	emulator.own = 0; // From here the emulator's giving them back is counted in let_go.
	// The emulator's registration is given back for it first, as it would do itself: the system keeps a title's
	// apart from its own, and frames go to the title's while there is one.
	(void)original(CALLER_TITLE, NULL, NULL, NULL, 0);
	if (original(CALLER_SYSTEM, (void *)on_transmit, (void *)on_receive, &bridge, 0) != 0) {
		// Back as it was.
		emulator.own = original(CALLER_TITLE, emulator.own_transmit, receive, emulator.own_context, emulator.own_unknown) == 0;
		return;
	}
	bridge.registered = 1;
	memcpy(emulator.begins, receive, sizeof emulator.begins);
	emulator.context = emulator.own_context;
	if (emulator.let_go == let_go) {
		emulator.receive = (ReceiveCall)(uintptr_t)receive;
		emulator.asked++;
	}
	plat_log("main: the callbacks taken over from the emulator: its game is carried from here");
}

// Gives the frame callbacks up as soon as an original Xbox game starts, before its network card does, and takes
// them back for a room that is still joined once the game is left.
static void emulator_tick(void)
{
	static int before;
	emulator_watch_start();
	const int now = emulator_running();
	if (now != before) {
		before = now;
		emulator.since_ms = plat_ms();
		emulator.asked_before = emulator.asked;
		plat_log(!now ? "main: the original Xbox game was left"
			: emulator_carried() ? "main: an original Xbox game runs: the plugin holds the frame callbacks for it"
			: "main: an original Xbox game runs: the frame callbacks are left to it");
		if (!now) {
			emulator.receive = NULL;
			search.length = 0;
			emulator.own = 0; // The system took them back as the title ended.
			emulator.title = emulator.version = 0;
			emulator.hosts = 0;
		}
	}
	static uint32_t own_logged;
	if (emulator.own != own_logged) {
		own_logged = emulator.own;
		if (own_logged)
			plat_log("main: the emulator holds the frame callbacks itself: nothing is carried");
	}
	if (now && carrying_wanted())
		emulator_take_over();
	// The emulator asked for the callbacks: the game has started its network. Which game it is stands in its
	// executable, long before the game sends a frame that names it. Read here and not where the request is seen:
	// that is the emulator's own thread.
	const uint32_t asked = emulator.asked;
	if (now && emulator.receive && asked != emulator.read_for) {
		uint32_t version = 0;
		const uint32_t id = xbox_executable("\\??\\D:\\default.xbe", &version, emulator.name, sizeof emulator.name);
		emulator.read_for = asked;
		// The same game again is one that changed to another of its executables, or was started over: it keeps
		// what its player chose.
		if (id != emulator.title) {
			emulator.hosts = 0;
			emulator.version = version;
			emulator.title = id;
		}
		plat_log(id ? "main: the original Xbox game set its network up: game %08X version %u"
			: "main: the original Xbox game set its network up: its executable could not be read (%08X %u)", (unsigned)id,
			(unsigned)version);
	}
	static uint32_t logged[7];
	static uint64_t logged_ms;
	const uint32_t counts[7] = { emulator.asked, emulator.let_go, emulator.sent, emulator.to_game, emulator.taken, emulator.ended,
		emulator.repeated };
	if (memcmp(counts, logged, sizeof counts) && plat_ms() - logged_ms >= 5000) {
		memcpy(logged, counts, sizeof counts);
		logged_ms = plat_ms();
		plat_log("main: emulator: asked %u, let go %u, ended %u, sent %u (and %u searches repeated), to the game %u (taken %u), game %08X version %u, holds %d",
			(unsigned)counts[0], (unsigned)counts[1], (unsigned)counts[5], (unsigned)counts[2], (unsigned)counts[6],
			(unsigned)counts[3], (unsigned)counts[4], (unsigned)emulator.title, (unsigned)emulator.version, emulator.receive != NULL);
	}
	if (now)
		callbacks(emulator_carried() && carrying_wanted());
	else if (joined && bridge.running)
		callbacks(1);
}

static void bridge_start(room *joined)
{
	bridge.joined = joined;
	bridge.mac_count = 0;
	bridge.stop = 0;
	bridge.running = 1;
	if (plat_thread(sender, NULL)) // It sends to peers, through the peer connection code.
		bridge.running = 0;
	callbacks(1);
}

static void bridge_stop(void)
{
	bridge.stop = 1;
	for (uint32_t waited = 0; bridge.running && waited < 50; waited++)
		plat_sleep(100);
}

static int ping_state; // ping.h

static void ping_report(void)
{
	static const char *const SAID[] = { "this kernel build is not known, left alone", "already removed by other software",
		"removed", "unexpected code there, left alone", "could not be written" };
	plat_log("main: ping limit: %s", SAID[ping_state]);
}

static char language_picked[STRINGS_CODE_BYTES], language_shown[STRINGS_CODE_BYTES];

static void report(room *joined)
{
	ping_report();
	plat_log("main: language %s", language_shown);
	uint32_t base, bytes, used, peak, failed;
	plat_xenon_memory(&base, &bytes, &used, &peak, &failed);
	plat_log("main: room %s, relays up %d, peers %d; frames out %u (%u to one peer), in %u, dropped %u, refused %u; "
		"memory at 0x%08X: %u of %u bytes in use, peak %u, %u refused; threads %u+%u; clock %u",
		joined ? "joined" : "none", joined ? room_relays_up(joined) : 0, joined ? room_connected(joined) : 0,
		(unsigned)bridge.out, (unsigned)bridge.out_directed, (unsigned)bridge.in, (unsigned)bridge.dropped,
		(unsigned)bridge.refused, (unsigned)base, (unsigned)used, (unsigned)bytes, (unsigned)peak, (unsigned)failed,
		(unsigned)plat_xenon_threads(), (unsigned)juice_shim_threads(), (unsigned)plat_unix_time());
}

// --- Notifications: the system's pop-ups, so a player in a game sees what the plugin did. ---

static uint32_t notifications = 1; // on unless the player turned them off
static int room_visit;        // the room named in room_name is for a visit: not kept
static uint32_t visit_title; // the visited lobby's game, once it has been seen running
static int lobby_listening_now(void);
static uint32_t rooms_made; // counts the rooms made: a new room can have the address of the one before

// The system's function and what it is given. The system shows a notification only when a thread of the running
// title's process asks: asked from the plugin's own (system) thread it takes the call and shows nothing.
typedef void (*notify_call)(uint32_t type, uint32_t user, uint32_t priority, const uint16_t *text, void *context);
static notify_call notify_system;

static void notify_thread(void *text)
{
	enum { TYPE_STAR = 14, ANY_USER = 0xFF, PRIORITY_HIGH = 2 };
	notify_system(TYPE_STAR, ANY_USER, PRIORITY_HIGH, text, NULL);
}

// |logged| is what the log gets in place of the text: another player's name is shown, never logged.
static void notify_logged(const char *text, const char *logged)
{
	enum { ORDINAL_NOTIFY = 0x290, TEXTS = 4, CHARS = 120, STACK_BYTES = 16 * 1024, TITLE_THREAD = 0 };
	// The system may read the text after the call returns: each of the last few has its own memory.
	static uint16_t wide[TEXTS][CHARS];
	static uint32_t next;
	static const char PREFIX[] = "Silta360: ";
	plat_log("main: notification%s: %s", notifications ? "" : " (off)", logged);
	if (!notifications)
		return;
	HANDLE xam = 0;
	void *address = NULL;
	if (!notify_system && XexGetModuleHandle("xam.xex", &xam) == 0 &&
		NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_NOTIFY, &address)))
		notify_system = (notify_call)address;
	if (!notify_system) {
		plat_log("main: notification: the system's function was NOT FOUND");
		return;
	}
	uint16_t *const out = wide[next++ % TEXTS];
	uint32_t at = 0;
	for (; PREFIX[at]; at++)
		out[at] = (uint8_t)PREFIX[at];
	str_widen(out + at, CHARS - 1 - at, text);
	// A short thread of the title's process makes the call and ends.
	HANDLE thread = 0;
	uint32_t id = 0;
	const NTSTATUS status = ExCreateThread(&thread, STACK_BYTES, &id, NULL, (void *)notify_thread, out, TITLE_THREAD);
	if (NT_SUCCESS(status))
		(void)NtClose(thread);
	plat_log("main: notification: %s (0x%08X)", NT_SUCCESS(status) ? "handed to the system" : "NO THREAD", (unsigned)status);
}

// A text of texts.h as a notification, with its {0}. The log gets it in English, and logged_argument in place of
// the argument: another player's name is shown, never logged.
static void say_logged(int id, const char *argument, const char *logged_argument)
{
	char shown[400], logged[200];
	(void)str_format(shown, sizeof shown, str(id), argument, NULL);
	(void)str_format(logged, sizeof logged, str_english(id), logged_argument, NULL);
	notify_logged(shown, logged);
}

static void say(int id, const char *argument)
{
	say_logged(id, argument, argument);
}

// The gamertag of the first signed-in player, "" for none. At most 15 letters.
static void gamertag(char name[20])
{
	name[0] = 0;
	for (uint32_t user = 0; user < 4 && !name[0]; user++)
		if (XamUserGetSigninState(user) && XamUserGetName(user, name, 16))
			name[0] = 0;
	name[15] = 0;
}

static uint32_t in_lobby_now(void);

// "NAME connected to the lobby", with "a player" for a member that told no name.
static void say_player(const char *name, int came)
{
	const int id = came ? (in_lobby_now() ? STR_Notify_PlayerConnectedLobby : STR_Notify_PlayerConnected)
		: (in_lobby_now() ? STR_Notify_PlayerDisconnectedLobby : STR_Notify_PlayerDisconnected);
	say_logged(id, name[0] ? name : str(STR_Text_APlayer), name[0] ? "(a name)" : str_english(STR_Text_APlayer));
}

// A player came or went: said once each, from the plugin's own thread. A member's name comes a moment after its
// connection, and never from one that sends none, so the arrival waits a little for it.
static void notify_players(void)
{
	enum { HOLD_MS = 4000 };
	static struct {
		uint64_t id, since_ms;
		char name[ROOM_NAME_BYTES];
		int said, here;
	} known[SILTA_PEERS];
	static room_peer peers[SILTA_PEERS];
	static uint32_t before_room;
	if (rooms_made != before_room || !joined) { // another room: the players of the one before did not leave the player
		before_room = rooms_made;
		memset(known, 0, sizeof known);
	}
	int count = joined && !lobby_listening_now() ? room_peers(joined, peers, SILTA_PEERS) : 0;
	if (count > SILTA_PEERS)
		count = SILTA_PEERS;
	const uint64_t now = plat_ms();
	for (int k = 0; k < SILTA_PEERS; k++)
		known[k].here = 0;
	for (int i = 0; i < count; i++) {
		if (!peers[i].connected || !peers[i].id)
			continue;
		int at = -1;
		for (int k = 0; k < SILTA_PEERS; k++)
			if (known[k].id == peers[i].id)
				at = k;
		for (int k = 0; k < SILTA_PEERS && at < 0; k++)
			if (!known[k].id) {
				at = k;
				memset(&known[k], 0, sizeof known[k]);
				known[k].id = peers[i].id;
				known[k].since_ms = now;
			}
		if (at < 0)
			continue;
		known[at].here = 1;
		if (peers[i].name[0])
			memcpy(known[at].name, peers[i].name, sizeof known[at].name);
		if (!known[at].said && (known[at].name[0] || now - known[at].since_ms >= HOLD_MS)) {
			known[at].said = 1;
			say_player(known[at].name, 1);
		}
	}
	for (int k = 0; k < SILTA_PEERS; k++)
		if (known[k].id && !known[k].here) {
			if (known[k].said)
				say_player(known[k].name, 0);
			known[k].id = 0;
		}
}

// A member a connection could not be made with: said once for each, as long as it stays unreachable.
static void notify_unreachable(void)
{
	static uint64_t said[SILTA_PEERS];
	uint64_t now[SILTA_PEERS];
	int count = joined && !lobby_listening_now() ? room_unreachable(joined, now, SILTA_PEERS) : 0;
	if (count > SILTA_PEERS)
		count = SILTA_PEERS;
	for (int i = 0; i < count; i++) {
		int known = 0;
		for (int k = 0; k < SILTA_PEERS; k++)
			known |= said[k] == now[i];
		if (!known)
			say(in_lobby_now() ? STR_Notify_UnreachableLobby : STR_Notify_UnreachableRoom, NULL);
	}
	memset(said, 0, sizeof said);
	memcpy(said, now, (size_t)count * sizeof now[0]);
}

// Once, when the plugin starts: whether a newer release exists. The page is asked on a thread of its own, and the
// player is told by the main one, over the dashboard or whatever runs by then.
static volatile int update_state; // 0 not asked, 1 asking, 2 newer found, 3 said or nothing to say
static char update_latest[16];

static void update_run(void *context)
{
	(void)context;
	char latest[16] = "";
	const int newer = update_check(SILTA_UPDATE_URL, SILTA_VERSION, latest);
	plat_log("main: update check: %s %s", newer < 0 ? "the page could not be asked" : newer ? "newer release" : "nothing newer", latest);
	if (newer > 0)
		memcpy(update_latest, latest, sizeof update_latest);
	__sync_synchronize();
	update_state = newer > 0 ? 2 : 3;
}

static void update_tick(void)
{
	if (update_state == 0) {
		update_state = 1;
		if (plat_thread_light(update_run, NULL))
			update_state = 3;
	} else if (update_state == 2) {
		update_state = 3;
		say(STR_Notify_Update, NULL);
	}
}

// The room tells the connected players this console's gamertag; looked up again every few seconds, since the
// player can sign out or in as someone else.
static void name_tick(void)
{
	static uint64_t next_ms;
	static room *told;
	const uint64_t now = plat_ms();
	if (!joined) {
		told = NULL;
		return;
	}
	if (joined == told && now < next_ms)
		return;
	told = joined;
	next_ms = now + 3000;
	char name[20];
	gamertag(name);
	room_set_name(joined, name);
}

// --- More root certificates: roots.pem beside the plugin, for relays the built-in roots don't cover. ---

static char settings_path[280];

static void roots_load(void)
{
	static const char FILE_NAME[] = "roots.pem", SETTINGS_NAME[] = "silta360.ini";
	static char path[280], pem[24 * 1024];
	const size_t length = strlen(settings_path);
	const size_t folder = length >= sizeof SETTINGS_NAME - 1 ? length - (sizeof SETTINGS_NAME - 1) : 0;
	if (!folder || folder + sizeof FILE_NAME > sizeof path)
		return;
	memcpy(path, settings_path, folder);
	memcpy(path + folder, FILE_NAME, sizeof FILE_NAME);
	const int32_t bytes = plat_xenon_read_file(path, pem, sizeof pem);
	if (bytes <= 0)
		return;
	plat_log("main: roots.pem, %d bytes: %s", (int)bytes, ws_add_roots(pem, (size_t)bytes + 1) ? "NOT ALL PARSED" : "added");
}

// --- Settings: silta360.ini beside the plugin: "room=NAME" for the room to be in, "auto=0" for no automatic
// lobbies, "notice=1" once the player closed the notice, "xbox=1" to carry original Xbox games,
// and a "relay=wss://..." line for each relay to use in place of the built-in ones. ---

static char room_name[SILTA_ROOM_NAME_BYTES]; // the kept room, which the player chose
static uint32_t automatic = 1; // join a lobby of the running game by itself; on unless the player turned it off
static uint32_t guide_menu = 1; // the Guide button pressed twice opens the plugin's menu; on unless turned off
static uint64_t guide_owed_ms;  // when it was pressed twice and the menu is still to be shown, 0 otherwise
// Whether the player has closed, once, the notice of what automatic lobbies share. Until then they do nothing:
// no lobby is listened in or joined, nothing is listed and no gamertag is sent.
static uint32_t notice_seen;

static int automatic_on(void)
{
	return automatic && notice_seen;
}

// An original Xbox game could be carried somewhere: into a lobby the player is asked about, or into their room.
static int carrying_wanted(void)
{
	return automatic || room_name[0];
}
static uint32_t in_lobby, lobby_title;
// A host's own lobby the plugin is in (directory.h): its code, the name its host typed, whether the game here is
// that host.
static char lobby_code[DIRECTORY_CODE_BYTES], lobby_label[DIRECTORY_LABEL_BYTES];
static int lobby_own;
// The game's shared lobby is left alone: a question is on screen, the player said no, or the game here hosts and
// has no lobby of its own.
static int lobby_hold;
static uint32_t lobby_listening; // in the lobby's room without the others knowing, waiting for a reason to join

static uint32_t in_lobby_now(void)
{
	return in_lobby;
}

static int lobby_listening_now(void)
{
	return lobby_listening != 0;
}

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

// --- The language of the texts (texts.h): "lang=CODE" in the settings for one the player picked in an app,
// otherwise the console's. Its file is lang\silta360.CODE.txt beside the plugin; without one, English. ---

// The console's language, 0 when it cannot be read. Not XGetLanguage's answer: that knows only the first nine and
// gives English on a console set to a later one (Polish, Russian, Swedish, Turkish, Norwegian, Dutch, Simplified Chinese).
static uint32_t console_language(void)
{
	uint32_t language = 0;
	uint16_t bytes = 0;
	const NTSTATUS status = ExGetXConfigSetting(XCONFIG_USER_CATEGORY, XCONFIG_USER_LANGUAGE, &language, sizeof language, &bytes);
	return status < 0 ? 0 : language;
}

static void language_load(void)
{
	static const char SETTINGS_NAME[] = "silta360.ini";
	static char path[320], file[24 * 1024 + 1];
	char candidates[STRINGS_CANDIDATES][STRINGS_CODE_BYTES];
	const size_t length = strlen(settings_path);
	const size_t folder = length >= sizeof SETTINGS_NAME - 1 ? length - (sizeof SETTINGS_NAME - 1) : 0;
	// Countries up to 111 and locales up to 43, as the system's own call for the locale asks.
	const uint32_t language = console_language(), country = XamGetLocaleEx(111, 43);
	const int count = str_candidates(language_picked, language, country, candidates);
	(void)str_use(NULL, 0);
	strcpy(language_shown, "en");
	for (int i = 0; i < count && folder; i++) {
		buffer name = { path, 0, sizeof path - 1, 0 };
		if (!strcmp(candidates[i], "en"))
			break;
		// Only a console set to Chinese draws with the font that has all of that Chinese's characters.
		if ((!strncmp(candidates[i], "zh-hant", 7) && language != 8)
		 || (!strncmp(candidates[i], "zh-hans", 7) && language != 17))
			continue;
		memcpy(path, settings_path, folder);
		name.length = (uint32_t)folder;
		put(&name, "lang\\silta360.");
		put(&name, candidates[i]);
		put(&name, ".txt");
		path[name.length] = 0;
		const int32_t bytes = plat_xenon_read_file(path, file, sizeof file - 1);
		if (bytes <= 0)
			continue;
		const int taken = str_use(file, (uint32_t)bytes);
		strcpy(language_shown, candidates[i]);
		plat_log("main: language %s: %d of %d texts", candidates[i], taken, (int)STR_COUNT);
		return;
	}
	plat_log("main: language: English (console language %u, country %u, picked \"%s\")", (unsigned)language,
		(unsigned)country, language_picked);
}

static void settings_load(void)
{
	static char text[1024];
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
		if (!strncmp(line, "relay=", 6))
			(void)relay_add(line + 6);
		if (!strncmp(line, "notify=", 7))
			notifications = line[7] != '0';
		if (!strncmp(line, "notice=", 7))
			notice_seen = line[7] == '1';
		if (!strncmp(line, "xbox=", 5))
			emulator.carry = line[5] != '0';
		if (!strncmp(line, "guide=", 6))
			guide_menu = line[6] != '0';
		if (!strncmp(line, "lang=", 5) && strlen(line + 5) < sizeof language_picked)
			strcpy(language_picked, line + 5);
		line = last ? end + 1 : NULL;
	}
}

static void settings_save(void)
{
	static char text[SILTA_ROOM_NAME_BYTES + 80 + SILTA_RELAYS * (SILTA_RELAY_BYTES + 8)];
	if (!settings_path[0])
		return;
	strcpy(text, "room=");
	strcpy(text + 5, room_visit ? "" : room_name);
	strcpy(text + strlen(text), automatic ? "\r\nauto=1\r\n" : "\r\nauto=0\r\n");
	strcpy(text + strlen(text), notifications ? "notify=1\r\n" : "notify=0\r\n");
	strcpy(text + strlen(text), notice_seen ? "notice=1\r\n" : "notice=0\r\n");
	if (!emulator.carry)
		strcpy(text + strlen(text), "xbox=0\r\n");
	strcpy(text + strlen(text), guide_menu ? "guide=1\r\n" : "guide=0\r\n");
	if (language_picked[0]) {
		strcpy(text + strlen(text), "lang=");
		strcpy(text + strlen(text), language_picked);
		strcpy(text + strlen(text), "\r\n");
	}
	for (int i = 0; i < own_relay_count; i++) {
		strcpy(text + strlen(text), "relay=");
		strcpy(text + strlen(text), own_relay[i]);
		strcpy(text + strlen(text), "\r\n");
	}
	if (plat_xenon_write_file(settings_path, text, (uint32_t)strlen(text)))
		plat_log("main: settings not written to %s", settings_path);
}

// Once while the plugin is loaded: the system's session calls are watched, to tell a game that hosts from one that
// searches.
static void watch_start(void)
{
	static int tried;
	if (tried)
		return;
	tried = 1;
	const int failed = host_watch_start();
	plat_log("main: telling hosts apart: %s", !failed ? "yes" : failed == 1 ? "no, the system calls cannot be watched"
		: "no, the system's code cannot be written");
}

// A room's name is its secret: everyone who gives the same name is in the same room.
static void join_room(const char *name, uint32_t lobby, int listen)
{
	if (joined || !name[0])
		return;
	room_config config = { 0 };
	config.secret = (const uint8_t *)name;
	config.secret_bytes = strlen(name);
	config.relays = relays_in_use(&config.relay_count);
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
	rooms_made++;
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
	lobby_code[0] = lobby_label[0] = 0;
	lobby_own = 0;
	if (!automatic_on())
		callbacks(0);
	plat_log("main: left the room");
}

// --- Automatic lobbies: one room per game, joined when the game uses System Link and no room was chosen. ---

static uint32_t running_title(void)
{
	enum { DASHBOARD = 0xFFFE07D1 };
	// An original Xbox game counts once it has named itself in a frame.
	if (emulator_running())
		return emulator_carried() ? emulator.title : 0;
	const uint32_t title = xam_title();
#ifdef SILTA_DEV_PORT
	if (dev_title && title && title != DASHBOARD)
		return dev_title;
#endif
	return title == DASHBOARD ? 0 : title;
}

// An original Xbox game whose frames the plugin carries. It gets no lobby by itself: its player is asked once,
// when the game sets its network up (named_tick).
static int xbox_game(void)
{
	return emulator_carried() && emulator_running();
}

// Whether the game here hosts: the system calls a host makes, or for an original Xbox game what its player chose.
static int game_hosts(void)
{
	return xbox_game() ? emulator.hosts : host_watching() && host_hosting();
}

// The lobby's name is public by design: anyone, on any software that speaks the room protocol, who names the same
// room is in it.
// A game's first lobby has no number; the ones used when it is full are numbered from 2.
static void lobby_name(uint32_t title, uint32_t number, char *out)
{
	static const char PREFIX[] = "Silta360 lobby ", HEX[] = "0123456789ABCDEF";
	char *at = out + sizeof PREFIX - 1;
	memcpy(out, PREFIX, sizeof PREFIX - 1);
	for (int i = 0; i < 8; i++)
		*at++ = HEX[title >> (28 - 4 * i) & 15];
	if (number > 1) {
		*at++ = ' ';
		if (number >= 10)
			*at++ = (char)('0' + number / 10 % 10);
		*at++ = (char)('0' + number % 10);
	}
	*at = 0;
}

// How many members a lobby takes before newcomers go to the game's next one. Every member connects to every
// other and sends each its broadcasts, so this bounds the traffic as well.
#ifndef SILTA_LOBBY_MEMBERS
#define SILTA_LOBBY_MEMBERS 12
#endif
static uint32_t lobby_number = 1;

// With automatic lobbies on and no room chosen, the plugin listens in the running game's lobby without joining:
// it connects to the relays but says nothing. It joins when the console sends System Link traffic (a search), or
// when the game here hosts and someone else announces themselves, because a console that hosts sends nothing
// until a search reaches it. It goes back to listening after two minutes without traffic of its own.
// Where the plugin cannot tell that a game hosts (host.h), it joins for anyone who announces; a console that
// joined so and never sent anything was not hosting, and then ignores others for a while.
// Listening also tells how many members the lobby has. A console about to join a full one listens in the game's
// next lobby instead, and so on; it starts again from the first when it goes back to listening.
static void lobby_tick(void)
{
	enum { IDLE_MS = 120000, DEAF_MS = 600000, SETTLE_MS = 4000, LOBBIES = 8 };
	static int want, want_fresh;
	static uint64_t relays_since_ms;
	static uint32_t seen, sent_at_join, title_before;
	static uint64_t seen_ms, deaf_until_ms;
	static int hosting_before;
	static host_counts calls_before;
	// While the notice is owed, the game is watched on this console only, to know when to show it: nothing is
	// listened to or joined.
	const int owed = automatic && !notice_seen && !room_name[0];
	if (!automatic_on() || room_name[0]) {
		if (in_lobby)
			leave();
		if (!joined && !owed)
			callbacks(0);
		want = 0;
		lobby_number = 1;
		if (!owed)
			return;
	}
	callbacks(1); // To see the game's first System Link frame.
	watch_start();
	const uint64_t now = plat_ms();
	const uint32_t count = bridge.link_seen, title = running_title();
	if (title != title_before) {
		title_before = title;
		host_forget();
	}
	if (owed)
		return;
	const int xbox = xbox_game();
	const int hosting = xbox ? emulator.hosts : host_hosting();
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
	const int hosts_own = lobby_own && hosting, coded = lobby_code[0] != 0;
	if (joined && in_lobby && title != lobby_title) {
		plat_log("main: lobby of %08X: the game ended", (unsigned)lobby_title);
		leave();
		want = 0;
		lobby_number = 1;
	}
	// An original Xbox game is in the lobby its player chose, or in none: no shared lobby for it.
	if (!joined && title && !lobby_hold && !xbox) {
		char name[40];
		lobby_name(title, lobby_number, name);
		lobby_title = title;
		relays_since_ms = 0;
		join_room(name, 1, 1);
		return;
	}
	if (!joined || !in_lobby)
		return;
	if (lobby_listening) {
		const int heard = room_heard(joined) && (host_watching() ? hosting : now >= deaf_until_ms);
		if (lobby_hold)
			want = 0;
		else if ((fresh || heard) && !want) {
			want = 1;
			want_fresh = fresh;
		}
		// The count of members is good once the relays have had a moment to hand over what they hold.
		if (!room_relays_up(joined))
			relays_since_ms = 0;
		else if (!relays_since_ms)
			relays_since_ms = now;
		if (want && relays_since_ms && now - relays_since_ms >= SETTLE_MS) {
			const int members = room_members_seen(joined);
			if (members >= SILTA_LOBBY_MEMBERS && lobby_number < LOBBIES) {
				plat_log("main: lobby %u of %08X is full (%d members); trying the next", (unsigned)lobby_number,
					(unsigned)title, members);
				leave();
				lobby_number++;
				return;
			}
			say(lobby_number > 1 ? STR_Notify_JoinedAnotherLobby : STR_Notify_JoinedGameLobby, NULL);
			plat_log("main: lobby %u of %08X: joining, %s", (unsigned)lobby_number, (unsigned)title,
				want_fresh ? "the game uses System Link"
				: hosting ? "the game hosts and someone is looking for players" : "someone is looking for players");
			lobby_listening = 0;
			sent_at_join = want_fresh ? count - 1 : count;
			seen_ms = now;
			want = 0;
			room_activate(joined);
		}
	} else if (hosts_own || (xbox && coded)) {
		// A host waits in its own lobby for as long as it hosts. So does an original Xbox game in the lobby its
		// player chose as the game started: minutes can pass before the player opens the game's System Link menu.
		seen_ms = now;
	} else if (now - seen_ms > IDLE_MS) {
		// Leaving says bye; the next tick listens again.
		const int sent_nothing = !coded && count == sent_at_join;
		plat_log("main: lobby of %08X: idle%s", (unsigned)lobby_title, sent_nothing ? ", and this console sent nothing" : "");
		if (sent_nothing)
			deaf_until_ms = now + DEAF_MS;
		char closed[DIRECTORY_CODE_BYTES];
		const int own = lobby_own;
		strcpy(closed, lobby_code);
		leave();
		say(own ? STR_Notify_LobbyClosed : STR_Notify_LeftIdle, closed);
		lobby_number = 1;
	}
}

// --- The public directory of hosted games (directory.h). ---

// The running game's name as its own files give it, for the directory entry: UTF-8, "" when it has none.
static void title_name(uint32_t title, char *out, size_t size)
{
	// The game's own description of itself is a resource of its program named by the title's number: a small
	// database, in which the table of strings for a language holds the title's name under a fixed number.
	enum { HEADER = 24, ENTRY = 18, FREE = 8, STRINGS = 3, ENGLISH = 1, NAME = 0x8000 };
	static const char HEX[] = "0123456789ABCDEF";
	char section[9];
	const uint8_t *data = NULL;
	uint32_t bytes = 0;
	out[0] = 0;
	for (int i = 0; i < 8; i++)
		section[i] = HEX[(title >> (28 - 4 * i)) & 15];
	section[8] = 0;
	if (!XexExecutableModuleHandle || !*XexExecutableModuleHandle ||
		!NT_SUCCESS(XexGetModuleSection(*XexExecutableModuleHandle, section, (const void **)&data, &bytes)) || !data ||
		bytes < HEADER || memcmp(data, "XDBF", 4))
		return;
#define BE32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
#define BE16(p) ((uint32_t)(p)[0] << 8 | (p)[1])
	const uint32_t entries = BE32(data + 8), used = BE32(data + 12), frees = BE32(data + 16);
	if (entries > 4096 || frees > 4096 || used > entries)
		return;
	const uint32_t base = HEADER + entries * ENTRY + frees * FREE;
	if (base > bytes)
		return;
	for (uint32_t i = 0; i < used; i++) {
		const uint8_t *entry = data + HEADER + i * ENTRY;
		if (BE16(entry) != STRINGS || BE32(entry + 2) != 0 || BE32(entry + 6) != ENGLISH)
			continue;
		const uint32_t offset = BE32(entry + 10), length = BE32(entry + 14);
		if (offset > bytes - base || length > bytes - base - offset || length < 14)
			return;
		const uint8_t *table = data + base + offset, *const end = table + length;
		if (memcmp(table, "XSTR", 4))
			return;
		const uint32_t count = BE16(table + 12);
		table += 14;
		for (uint32_t s = 0; s < count && end - table >= 4; s++) {
			const uint32_t id = BE16(table), text = BE16(table + 2);
			table += 4;
			if (text > (uint32_t)(end - table))
				return;
			if (id == NAME) {
				const uint32_t take = text < size - 1 ? text : (uint32_t)size - 1;
				memcpy(out, table, take);
				out[take] = 0; // The directory code takes out what is not text.
				return;
			}
			table += text;
		}
		return;
	}
#undef BE32
#undef BE16
}

static directory *browsing;
static uint64_t browse_until_ms;

static void browse_stop(void)
{
	if (!browsing)
		return;
	directory_close(browsing);
	browsing = NULL;
	plat_log("main: directory: closed");
}

// While a game here hosts in its public lobby, its entry is published and kept fresh; when it stops, once more to
// say so. A room with a name of the player's own is never published.
static void directory_tick(void)
{
	static nostr_keys keys; // One publisher while the plugin is loaded, unrelated to anything else of the console's.
	static int have_keys, published;
	static int64_t published_at;
	static uint32_t published_players, published_title, published_lobby;
	static char published_code[DIRECTORY_CODE_BYTES], published_label[DIRECTORY_LABEL_BYTES];
	static char name[DIRECTORY_NAME_BYTES];
	static uint32_t name_title;
	static char text[1400];
	if (browsing && plat_ms() > browse_until_ms)
		browse_stop();
	const uint32_t title = running_title();
	// A lobby of someone else's is theirs to list, and a host without a lobby of its own keeps its game local.
	const int hosting = automatic_on() && !room_name[0] && joined && in_lobby && title && title == lobby_title &&
		game_hosts() && !lobby_hold && (lobby_own || !lobby_code[0]);
	if (!hosting && !published)
		return;
	if (!have_keys && nostr_keys_generate(&keys))
		return;
	have_keys = 1;
	const int64_t now = plat_unix_time();
	const uint32_t players = hosting ? (lobby_listening ? 1 : 1 + (uint32_t)room_connected(joined)) : 0;
	if (hosting && published && title == published_title && lobby_number == published_lobby &&
		!strcmp(lobby_code, published_code) && now - published_at < DIRECTORY_REFRESH_SECONDS && (players == published_players || now - published_at < 20))
		return;
	if (hosting && name_title != title) {
		name_title = title;
		if (xbox_game()) {
			strncpy(name, emulator.name, sizeof name - 1);
			name[sizeof name - 1] = 0;
		} else {
			title_name(title, name, sizeof name);
		}
	}
	buffer message = { text, 0, sizeof text, 0 };
	if (directory_entry(&message, &keys, now, hosting ? title : published_title, name,
		hosting ? lobby_number : published_lobby, hosting ? lobby_code : published_code,
		hosting ? lobby_label : published_label, players, hosting)) {
		plat_log("main: directory: the entry could not be made");
		published = 0;
		return;
	}
	// Through whichever relay connections there are; without any, the entry ages out by itself.
	if (joined)
		room_publish(joined, message.text, message.length);
	else if (browsing)
		directory_publish(browsing, message.text, message.length);
	plat_log("main: directory: %s %08X \"%s\", lobby %u, %u players%s", hosting ? "hosting" : "stopped hosting",
		(unsigned)(hosting ? title : published_title), name, (unsigned)(hosting ? lobby_number : published_lobby),
		(unsigned)players, joined || browsing ? "" : " (no relay connection: not sent)");
	// A host hears when its own lobby stops being hosted, and when the same lobby is hosted again before it closed.
	static char ended_code[SILTA_CODE_BYTES];
	if (!hosting && published && published_code[0] && !strcmp(lobby_code, published_code)) { // Not one it has left.
		strcpy(ended_code, published_code);
		say(STR_Notify_HostingEnded, published_code);
	} else if (hosting && lobby_code[0] && !strcmp(ended_code, lobby_code)) {
		ended_code[0] = 0;
		say(STR_Notify_LobbyOpenAgain, lobby_code);
	}
	published = hosting;
	published_at = now;
	published_players = players;
	published_title = title;
	published_lobby = lobby_number;
	if (hosting) {
		strcpy(published_code, lobby_code);
		strcpy(published_label, lobby_label);
	}
}

// --- Hosts' own lobbies. A game that starts hosting asks its player for a name: with one, the plugin opens a
// lobby of the host's own, with a code friends can be told, and lists it; cancelled, the game stays on the
// player's own network. A game that searches is put in the one lobby its title has, or the player is asked
// which. With none listed, the game's shared lobby is used as before. ---

static void lobby_enter(uint32_t title, const char *code, const char *label, int own)
{
	char name[40];
	leave(); // The shared lobby the plugin listened in.
	directory_lobby_name(title, 1, code, name);
	lobby_title = title;
	lobby_number = 1;
	join_room(name, 1, 0);
	if (!joined)
		return;
	strcpy(lobby_code, code);
	strncpy(lobby_label, label, sizeof lobby_label - 1);
	lobby_label[sizeof lobby_label - 1] = 0;
	lobby_own = own;
	plat_log("main: lobby %s of %08X: %s", code, (unsigned)title, own ? "opened" : "joined");
}

// "NAME's lobby" for the first signed-in player.
static void lobby_default_label(char *out, size_t size)
{
	char name[20];
	gamertag(name);
	(void)str_format(out, (uint32_t)size, str(name[0] ? STR_Text_PlayersLobby : STR_Text_MyLobby), name, NULL);
}

// The notice, shown by the plugin itself when a game first hosts or looks for players and the player has not yet
// closed it in an app: the console's launcher can start the plugin before any app was ever opened. Nonzero while
// it is owed or on screen, when no other question is asked.
static int notice_tick(void)
{
	enum { RETRY_MS = 5000 };
	const char *const BUTTONS[] = { str(STR_Button_GotIt), str(STR_Button_TurnOff) };
	static int showing;
	static uint32_t seen, shown_title;
	static uint64_t retry_ms;
	const uint32_t title = running_title(), count = bridge.link_seen;
	const int searched = count != seen;
	seen = count;
	if (showing) {
		const int answer = ask_poll(NULL, 0);
		if (answer == ASK_PENDING && title == shown_title)
			return 1;
		showing = 0;
		if (answer == ASK_PENDING) { // the game ended under it: asked again with the next game
			ask_abandon();
			(void)ask_poll(NULL, 0);
			return 0;
		}
		notice_seen = 1;
		if (answer == 1)
			automatic = 0;
		settings_save();
		plat_log("main: the notice was closed%s", automatic ? "" : ", and automatic lobbies turned off");
		return 0;
	}
	if (!automatic || notice_seen || room_name[0] || !title)
		return 0;
	const int watching = host_watching();
	// An original Xbox game is asked about its lobby as it starts, so the notice comes then.
	if (!(watching && host_hosting()) && !searched && !xbox_game())
		return 1;
	if (ask_waiting() || plat_ms() < retry_ms)
		return 1;
	if (ask_choice("Silta360", str(watching ? STR_Box_NoticeHosts : STR_Box_Notice), BUTTONS, 2)) {
		retry_ms = plat_ms() + RETRY_MS;
		return 1;
	}
	showing = 1;
	shown_title = title;
	plat_log("main: the notice is shown");
	return 1;
}

// Which of a game's hosted lobbies: two to a page with "More lobbies" when there are more than three. shown gets
// the lobby behind each button, -1 for "More lobbies". 0 when the question is up.
static int lobbies_ask(const directory_lobby *lobbies, int lobby_count, int *page, int shown[ASK_BUTTONS])
{
	enum { PAGE = 2 };
	static char captions[ASK_BUTTONS][ASK_BUTTON_CHARS * 3 + 1];
	const char *buttons[ASK_BUTTONS];
	const int paged = lobby_count > ASK_BUTTONS, each = paged ? PAGE : lobby_count;
	int buttons_made = 0;
	if (*page * PAGE >= lobby_count)
		*page = 0;
	for (int i = *page * PAGE; i < lobby_count && buttons_made < each; i++) {
		// "NAME CODE (N)", the name cut so that the code always shows.
		char label[19];
		strncpy(label, lobbies[i].label, sizeof label - 1);
		label[sizeof label - 1] = 0;
		buffer caption = { captions[buttons_made], 0, sizeof captions[0] - 1, 0 };
		put(&caption, label);
		put(&caption, label[0] ? " " : "");
		put(&caption, lobbies[i].code);
		put(&caption, " (");
		put_number(&caption, lobbies[i].players);
		put(&caption, ")");
		captions[buttons_made][caption.length] = 0;
		shown[buttons_made] = i;
		buttons[buttons_made] = captions[buttons_made];
		buttons_made++;
	}
	if (paged) {
		shown[buttons_made] = -1;
		buttons[buttons_made++] = str(STR_Button_MoreLobbies);
	}
	return ask_choice("Silta360", str(STR_Box_SeveralLobbies), buttons, buttons_made);
}

// Every original Xbox game tried starts its network within seconds of starting. Where the emulator has run for a
// good while and never asked for the frame callbacks, its game has no network on this console: something loaded
// before it keeps the emulator from them (a plugin that hides the console does). Said once for each game start.
// Some of these games search once each time the player refreshes the list, and a lobby's members take a moment
// to connect: such a search would reach nobody. So a game's last frame to everyone is sent into the lobby again
// every two seconds while the game sends none itself, for ten seconds or until the game talks to one console,
// which is a match. Only the game's own frame is repeated; the plugin makes none up. A host in a private room
// is not known to be one, and its last answer is repeated as well: for those ten seconds a match that was just
// closed may still be listed elsewhere. The game that hosts a lobby of its own is left alone.
static void search_tick(void)
{
	enum { REPEAT_MS = 2000, KEEP_MS = 10000 };
	static uint8_t frame[FRAME_BYTES];
	static uint64_t sent_ms;
	if (!xbox_game() || !emulator.receive || emulator.hosts || !joined || lobby_listening || !bridge.running ||
		(xam_title() != EMULATOR_TITLE && executable_title() != EMULATOR_TITLE))
		return;
	const uint64_t now = plat_ms();
	const uint32_t before = search.sequence;
	const uint32_t length = search.length;
	const uint64_t at = search.at_ms;
	if ((before & 1) || !length || length > sizeof frame || now - at < REPEAT_MS || now - at > KEEP_MS ||
		search.directed_ms >= at || now - sent_ms < REPEAT_MS)
		return;
	memcpy(frame, search.bytes, length);
	__sync_synchronize();
	if (search.sequence != before)
		return; // Being replaced: the game is searching by itself.
	sent_ms = now;
	queue(frame, length);
	emulator.repeated++;
}

static void xbox_blocked_tick(void)
{
	enum { WAIT_MS = 90000 };
	static uint64_t looked_for;
	static int told;
	if (told || !xbox_game() || !automatic_on() || emulator.own || emulator.asked != emulator.asked_before ||
		looked_for == emulator.since_ms || plat_ms() - emulator.since_ms < WAIT_MS)
		return;
	looked_for = emulator.since_ms;
	// Only a game that has a network at all: its executable lists the libraries it was built with.
	uint32_t version = 0;
	if (!xbox_executable("\\??\\D:\\default.xbe", &version, NULL, 0) || !xbox_executable_networked()) {
		plat_log("main: the original Xbox game never asked for the frame callbacks, and is not known to have a network");
		return;
	}
	told = 1; // Once while the plugin is loaded: it would be the same for every game.
	plat_log("main: the original Xbox game never asked for the frame callbacks: no network for it on this console");
	say(STR_Notify_XboxNoNetwork, NULL);
}

// --- The plugin's menu, opened with the Guide button pressed twice (guide_poll) ---
//
// A message box over whatever runs: where the player is, and up to three things to do about it. What it starts
// for the running game is done by named_tick.
static int menu_join;            // "Join" chosen for an Xbox 360 game: served as a search of the game's is
static int menu_xbox_ask;        // an original Xbox game's question is to be asked again
static uint32_t menu_left_title; // the game whose lobby was left from the menu: in none until the menu says so
static int execute(const char *command);

// Nonzero while the menu or its keyboard is on screen or about to be.
static int menu_tick(void)
{
	enum { NOTHING, MENU, ROOM };
	enum { LEAVE, JOIN, XBOX_ASK, PRIVATE_ROOM, AUTOMATIC };
	enum { RETRY_MS = 400, OWED_MS = 4000, LOBBIES = 12 };
	static int asking, actions[ASK_BUTTONS], made;
	static uint32_t asked_title;
	static uint64_t room_owed_ms, retry_ms;
	const uint64_t now = plat_ms();
	const uint32_t title = running_title();
	if (asking) {
		char typed[SILTA_ROOM_NAME_BYTES * 3] = "";
		if (title != asked_title && ask_waiting())
			ask_abandon(); // The system may have taken the dialog down with the title.
		const int answer = ask_poll(typed, sizeof typed);
		if (answer == ASK_PENDING)
			return 1;
		const int was = asking;
		asking = NOTHING;
		if (was == ROOM && answer == 0 && typed[0]) {
			// As from an app: the room is kept. As much of a long name as a room's name takes, whole characters.
			char command[SILTA_REQUEST_BYTES] = "j ";
			size_t length = strlen(typed);
			while (length >= SILTA_ROOM_NAME_BYTES || (length && ((unsigned char)typed[length] & 0xC0) == 0x80))
				length--;
			typed[length] = 0;
			strcpy(command + 2, typed);
			(void)execute(command);
		}
		if (was != MENU || answer < 0 || answer >= made)
			return 0;
		plat_log("main: menu: choice %d", actions[answer]);
		if (actions[answer] == LEAVE) {
			if (room_name[0]) {
				(void)execute("l");
				say(STR_Notify_LeftRoom, NULL);
			} else {
				char closed[DIRECTORY_CODE_BYTES];
				const int own = lobby_own;
				strcpy(closed, lobby_code);
				leave();
				emulator.hosts = 0;
				menu_left_title = title;
				if (own)
					say(STR_Notify_LobbyClosed, closed);
				else
					say(STR_Notify_LeftLobby, NULL);
			}
		} else if (actions[answer] == JOIN) {
			menu_left_title = 0;
			menu_join = 1;
		} else if (actions[answer] == XBOX_ASK) {
			menu_left_title = 0;
			menu_xbox_ask = 1;
		} else if (actions[answer] == PRIVATE_ROOM) {
			room_owed_ms = now;
			retry_ms = now + RETRY_MS; // The system is still closing the menu.
		} else if (actions[answer] == AUTOMATIC) {
			automatic = !automatic;
			settings_save();
			say(automatic ? STR_Notify_AutomaticOn : STR_Notify_AutomaticOff, NULL);
		}
		return room_owed_ms != 0;
	}
	if (room_owed_ms) {
		if (now - room_owed_ms > OWED_MS) {
			room_owed_ms = 0;
		} else if (now >= retry_ms) {
			if (ask_text("Silta360", str(STR_Box_MenuRoomName), room_visit ? "" : room_name)) {
				retry_ms = now + RETRY_MS;
			} else {
				asking = ROOM;
				asked_title = title;
				room_owed_ms = 0;
			}
		}
		return 1;
	}
	if (!guide_owed_ms)
		return 0;
	if (now - guide_owed_ms > OWED_MS || !guide_menu) {
		guide_owed_ms = 0;
		return 0;
	}
	if (now < retry_ms)
		return 1;
	if (ask_waiting()) { // A question of the plugin's own is up: that one first.
		guide_owed_ms = 0;
		return 0;
	}
	static char text[ASK_TEXT_CHARS * 3 + 1], first[ASK_BUTTON_CHARS * 3 + 1];
	const char *buttons[ASK_BUTTONS];
	char others[12], room[49];
	buffer digits = { others, 0, sizeof others - 1, 0 };
	const int in_room = joined && !lobby_listening;
	put_number(&digits, in_room ? (uint32_t)room_connected(joined) : 0);
	others[digits.length] = 0;
	made = 0;
	if (in_room && room_name[0] && !room_visit) {
		strncpy(room, room_name, sizeof room - 1);
		room[sizeof room - 1] = 0;
		(void)str_format(text, sizeof text, str(STR_Box_MenuRoom), room, others);
		actions[made] = LEAVE;
		buttons[made++] = str(STR_Button_LeaveRoom);
	} else if (in_room) {
		(void)str_format(text, sizeof text, str(lobby_code[0] ? STR_Box_MenuLobbyCode : STR_Box_MenuLobby),
			lobby_code[0] ? lobby_code : others, others);
		actions[made] = LEAVE;
		buttons[made++] = str(STR_Button_LeaveLobby);
	} else {
		(void)str_format(text, sizeof text, str(STR_Box_MenuNone), NULL, NULL);
		if (title && automatic_on() && !room_name[0] && xbox_game()) {
			actions[made] = XBOX_ASK;
			buttons[made++] = str(STR_Button_JoinOrCreate);
		} else if (title && automatic_on() && !room_name[0] && !game_hosts() && browsing) {
			static directory_lobby lobbies[LOBBIES];
			const int hosted = directory_lobbies(browsing, plat_unix_time(), title, lobbies, LOBBIES);
			char number[12];
			buffer count = { number, 0, sizeof number - 1, 0 };
			put_number(&count, (uint32_t)hosted);
			number[count.length] = 0;
			if (hosted > 0) {
				(void)str_format(first, sizeof first, str(hosted == 1 ? STR_Button_JoinLobby : STR_Button_JoinLobbies), number, NULL);
				actions[made] = JOIN;
				buttons[made++] = first;
			}
		}
	}
	actions[made] = PRIVATE_ROOM;
	buttons[made++] = str(STR_Button_PrivateRoom);
	actions[made] = AUTOMATIC;
	buttons[made++] = str(automatic ? STR_Button_AutomaticOff : STR_Button_AutomaticOn);
	if (ask_choice("Silta360", text, buttons, made)) {
		retry_ms = now + RETRY_MS; // The Guide is still closing: asked again in a moment.
		return 1;
	}
	plat_log("main: menu shown");
	guide_owed_ms = 0;
	asking = MENU;
	asked_title = title;
	return 1;
}

static void named_tick(void)
{
	enum { NOTHING, NAME, LOBBY, PRIVATE, NOBODY, XBOX };
	// An original Xbox game's question, once for a game, when it sets its network up: to be asked, then the lobby
	// to be picked or named, then settled. xbox_run is the game it was put for.
	enum { X_ASK, X_PICK, X_NAME, X_SETTLED };
	enum { FOLLOW_MS = 1000 };
	static int xbox_step, xbox_join_shown;
	static uint32_t xbox_run;
	enum { LIST_SETTLE_MS = 8000 };
	static uint32_t nobody_told_title; // the game the player was told of that nobody hosts it, once each time it starts
	static uint64_t list_since_ms;     // since when the list is being read
	enum { RETRY_MS = 5000, QUIET_MS = 60000, PRIVATE_QUIET_MS = 600000, BROWSE_MS = 90000, LOBBIES = 12, STAY = -2 };
	static int asking, declined, page, shown[ASK_BUTTONS], lobby_count;
	static int ask_again; // The chooser is owed: its next page was asked for, or the system was showing something else.
	static uint32_t seen, asked_title;
	static uint64_t retry_ms, quiet_until_ms;
	static directory_lobby lobbies[LOBBIES];
	const uint64_t now = plat_ms();
	const uint32_t title = running_title(), count = bridge.link_seen;
	const int active = automatic_on() && !room_name[0] && title;
	const int xbox = active && xbox_game();
	const int hosting = active && game_hosts();
	// Asked once for a game: again only for another game, or once the emulator was left.
	if (!emulator_running())
		xbox_run = 0;
	if (xbox && xbox_run != title) {
		xbox_run = title;
		xbox_step = X_ASK;
	}
	// In a private room of the player's own choosing, with a game running: see below.
	const int private = automatic_on() && room_name[0] && !room_visit && joined && !in_lobby && title;
	// "Join" from the menu is served as a search of the game's is.
	const int fresh = count != seen || menu_join;
	seen = count;
	if (menu_join) {
		menu_join = 0;
		quiet_until_ms = 0;
	}
	if (menu_xbox_ask) {
		menu_xbox_ask = 0;
		if (xbox)
			xbox_step = X_ASK;
	}
	if (!title)
		menu_left_title = 0;
	if (menu_tick())
		return;
	if (notice_tick())
		return;

	// A question outlives its game only as far as the system lets it: asked over a title that has ended, it is
	// given up, or nothing could ever be asked again.
	static uint32_t title_before;
	if (title != title_before && ask_waiting()) {
		plat_log("main: the title changed with a question up: given up");
		ask_abandon();
	}
	if (title != title_before)
		nobody_told_title = 0;
	if (!browsing)
		list_since_ms = 0;
	else if (!list_since_ms)
		list_since_ms = now;
	title_before = title;
	char typed[80] = "";
	const int answer = asking ? ask_poll(typed, sizeof typed) : ASK_PENDING;
	if (asking && answer != ASK_PENDING) {
		const int was = asking, still = active && title == asked_title;
		asking = NOTHING;
		if (was == XBOX && still && xbox) {
			// Join, where it was offered; then Create a lobby and Play offline. Back plays offline.
			const int chosen = answer < 0 ? 2 : answer + (xbox_join_shown ? 0 : 1);
			plat_log("main: original Xbox game %08X: %s", (unsigned)title,
				chosen == 0 ? "join a lobby" : chosen == 1 ? "create a lobby" : "play offline");
			xbox_step = chosen == 1 ? X_NAME : chosen == 2 ? X_SETTLED : lobby_count == 1 ? X_SETTLED : X_PICK;
			if (chosen == 0 && lobby_count == 1) {
				lobby_enter(title, lobbies[0].code, lobbies[0].label, 0);
				if (joined)
					say(STR_Notify_JoinedLobbyLook, lobbies[0].code);
			}
		} else if (was == NAME && answer == ASK_CANCELLED && still) {
			declined = 1;
			if (xbox)
				xbox_step = X_SETTLED;
			plat_log("main: the host named no lobby: the game stays on its own network");
			say(STR_Notify_StaysLocal, NULL);
		} else if (was == NAME && still && (hosting || (xbox && xbox_step == X_NAME)) && !lobby_own) {
			char code[DIRECTORY_CODE_BYTES], label[DIRECTORY_LABEL_BYTES];
			directory_code_make(code);
			if (!typed[0])
				lobby_default_label(typed, sizeof typed);
			strncpy(label, typed, sizeof label - 1);
			label[sizeof label - 1] = 0;
			lobby_enter(title, code, label, 1);
			if (xbox) {
				emulator.hosts = lobby_own;
				xbox_step = X_SETTLED;
			}
			if (lobby_own)
				say(STR_Notify_LobbyOpen, code);
		} else if (was == NOBODY) {
			plat_log("main: told that nobody hosts this game");
		} else if (was == PRIVATE) {
			const int valid = private && title == asked_title && answer >= 0 && answer < ASK_BUTTONS;
			if (valid && shown[answer] == -1) {
				page++;
				ask_again = 1;
			} else if (valid && shown[answer] >= 0) {
				const directory_lobby *const chosen = &lobbies[shown[answer]];
				plat_log("main: a public lobby chosen over the private room: the room is forgotten");
				room_name[0] = 0;
				settings_save();
				lobby_enter(title, chosen->code, chosen->label, 0);
				if (joined)
					say(STR_Notify_LeftRoomJoinedLobby, chosen->code);
			} else {
				quiet_until_ms = now + PRIVATE_QUIET_MS;
				plat_log("main: the player stays in the private room");
			}
		} else if (was == LOBBY && answer == ASK_CANCELLED) {
			quiet_until_ms = now + QUIET_MS;
			if (xbox)
				xbox_step = X_SETTLED;
			plat_log("main: no lobby chosen");
		} else if (was == LOBBY && still && answer >= 0 && answer < ASK_BUTTONS) {
			if (shown[answer] < 0) {
				page++;
				ask_again = 1;
			} else {
				const directory_lobby *const chosen = &lobbies[shown[answer]];
				lobby_enter(title, chosen->code, chosen->label, 0);
				if (xbox)
					xbox_step = X_SETTLED;
				if (joined)
					say(xbox ? STR_Notify_JoinedLobbyLook : STR_Notify_JoinedLobby, chosen->code);
			}
		}
	}
	if (!hosting)
		declined = 0; // Asked once each time the game starts hosting.
	if ((!active && !private) || title != asked_title)
		ask_again = 0;
	// A private room is easily forgotten: the player set it some day, and now looks for players in a game and
	// finds nobody, because everyone is in the public lobbies. So a search from a private room with nobody else in
	// it is offered the public lobbies being hosted, with staying in the room as the first choice.
	if (private) {
		watch_start();
		browse_until_ms = now + BROWSE_MS;
		if (!browsing) {
			int urls = 0;
			const char *const *const list = relays_in_use(&urls);
			browsing = directory_open(list, urls);
			plat_log("main: directory: %s for the running game", browsing ? "opened" : "COULD NOT BE OPENED");
		}
		if ((fresh || ask_again) && !asking && !(host_watching() && host_hosting()) && now >= quiet_until_ms && browsing &&
			!room_connected(joined)) {
			if (!ask_again) {
				lobby_count = directory_lobbies(browsing, plat_unix_time(), title, lobbies, LOBBIES);
				page = 0;
			}
			ask_again = 0;
			if (lobby_count > 0) {
				static char captions[ASK_BUTTONS][ASK_BUTTON_CHARS * 3 + 1];
				static char question[ASK_TEXT_CHARS * 3 + 1];
				const char *buttons[ASK_BUTTONS];
				// The room, then two lobbies, or one and "More lobbies" when there are more than two.
				const int paged = lobby_count > ASK_BUTTONS - 1, each = paged ? 1 : lobby_count;
				int buttons_made = 0;
				if (page >= lobby_count)
					page = 0;
				char room[15];
				strncpy(room, room_name, sizeof room - 1);
				room[sizeof room - 1] = 0;
				(void)str_format(captions[0], sizeof captions[0], str(STR_Button_StayInRoom), room, NULL);
				shown[0] = STAY;
				buttons[buttons_made++] = captions[0];
				for (int i = paged ? page : 0; i < lobby_count && buttons_made < 1 + each; i++) {
					char label[19];
					strncpy(label, lobbies[i].label, sizeof label - 1);
					label[sizeof label - 1] = 0;
					buffer caption = { captions[buttons_made], 0, sizeof captions[0] - 1, 0 };
					put(&caption, label);
					put(&caption, label[0] ? " " : "");
					put(&caption, lobbies[i].code);
					put(&caption, " (");
					put_number(&caption, lobbies[i].players);
					put(&caption, ")");
					captions[buttons_made][caption.length] = 0;
					shown[buttons_made] = i;
					buttons[buttons_made] = captions[buttons_made];
					buttons_made++;
				}
				if (paged) {
					shown[buttons_made] = -1;
					buttons[buttons_made++] = str(STR_Button_MoreLobbies);
				}
				char whole[49]; // As much of a long name as leaves the question room in the box.
				strncpy(whole, room_name, sizeof whole - 1);
				whole[sizeof whole - 1] = 0;
				(void)str_format(question, sizeof question, str(STR_Box_PrivateRoom), whole, NULL);
				if (ask_choice("Silta360", question, buttons, buttons_made)) {
					quiet_until_ms = now + RETRY_MS;
					ask_again = 1;
				} else {
					asking = PRIVATE;
				}
				asked_title = title;
			}
		}
		lobby_hold = asking != NOTHING;
		return;
	}
	if (!active) {
		lobby_hold = asking != NOTHING;
		return;
	}
	// The list is read for as long as a game runs, so that it is there when the game searches.
	browse_until_ms = now + BROWSE_MS;
	if (!browsing) {
		int urls = 0;
		const char *const *const list = relays_in_use(&urls);
		browsing = directory_open(list, urls);
		plat_log("main: directory: %s for the running game", browsing ? "opened" : "COULD NOT BE OPENED");
	}
	// An original Xbox game: its player is asked once, when the game has set its network up, and the game is in
	// the lobby chosen then or in none. The question waits for the list of hosted lobbies to come in.
	if (xbox) {
		const int ready = !asking && !ask_waiting() && now >= retry_ms;
		if (xbox_step == X_ASK && ready && list_since_ms && now - list_since_ms >= LIST_SETTLE_MS) {
			static char join[ASK_BUTTON_CHARS * 3 + 1];
			const char *buttons[ASK_BUTTONS];
			char number[12];
			buffer digits = { number, 0, sizeof number - 1, 0 };
			int buttons_made = 0;
			lobby_count = directory_lobbies(browsing, plat_unix_time(), title, lobbies, LOBBIES);
			page = 0;
			put_number(&digits, lobby_count);
			number[digits.length] = 0;
			(void)str_format(join, sizeof join, str(lobby_count == 1 ? STR_Button_JoinLobby : STR_Button_JoinLobbies), number, NULL);
			xbox_join_shown = lobby_count > 0;
			if (xbox_join_shown)
				buttons[buttons_made++] = join;
			buttons[buttons_made++] = str(STR_Button_CreateLobby);
			buttons[buttons_made++] = str(STR_Button_PlayOffline);
			if (ask_choice("Silta360", str(xbox_join_shown ? STR_Box_XboxJoinOrCreate : STR_Box_XboxCreate), buttons, buttons_made)) {
				retry_ms = now + RETRY_MS; // Another dialog is up: asked again in a moment.
			} else {
				asking = XBOX;
				asked_title = title;
				plat_log("main: original Xbox game %08X: asked, %d lobbies hosted", (unsigned)title, lobby_count);
			}
		} else if (xbox_step == X_PICK && ready) {
			// Refused while the system still closes the question before it: tried again soon.
			if (lobbies_ask(lobbies, lobby_count, &page, shown)) {
				retry_ms = now + FOLLOW_MS;
			} else {
				asking = LOBBY;
				asked_title = title;
			}
		} else if (xbox_step == X_NAME && ready) {
			char suggestion[DIRECTORY_LABEL_BYTES];
			lobby_default_label(suggestion, sizeof suggestion);
			if (ask_text("Silta360", str(STR_Box_NameLobby), suggestion)) {
				retry_ms = now + FOLLOW_MS;
			} else {
				asking = NAME;
				asked_title = title;
			}
		}
		ask_again = 0;
		lobby_hold = asking != NOTHING || !lobby_code[0];
		return;
	}
	int in_someones = joined && in_lobby && !lobby_listening;
	// A game that searched, found nothing and now hosts is still in the lobby its search took it to. Its session
	// is not shared before its player has said so: it leaves, and is asked.
	if (hosting && !lobby_own && in_someones) {
		plat_log("main: the game hosts now: leaving the lobby its search joined");
		leave();
		in_someones = 0;
	}
	const int left = menu_left_title == title; // Left from the menu: nothing by itself until the menu says so.
	if (hosting && !declined && !asking && !in_someones && now >= retry_ms && !left) {
		char suggestion[DIRECTORY_LABEL_BYTES];
		lobby_default_label(suggestion, sizeof suggestion);
		if (ask_text("Silta360", str(STR_Box_NameLobby), suggestion)) {
			retry_ms = now + RETRY_MS; // Another dialog is up: asked again in a moment.
		} else {
			asking = NAME;
			asked_title = title;
		}
	}
	// A host that stopped hosting and now searches wants someone else's game: its own lobby, which would stay a
	// while longer for a host that hosts again, is closed at once, and the search is served like any other.
	if (fresh && !hosting && lobby_own && !asking) {
		char closed[DIRECTORY_CODE_BYTES];
		strcpy(closed, lobby_code);
		plat_log("main: the game searches now: closing its own lobby %s", lobby_code);
		leave();
		say(STR_Notify_LobbyClosed, closed);
	}
	// Also from the shared lobby while nobody else is connected there: a game that goes on searching stays in it,
	// and would otherwise never get to a lobby that a host opened in the meantime.
	const int alone_in_shared = joined && in_lobby && !lobby_listening && !lobby_code[0] && !room_connected(joined);
	if ((fresh || ask_again) && !hosting && !asking && !lobby_code[0] && (!joined || lobby_listening || alone_in_shared) &&
		now >= quiet_until_ms && browsing && !left) {
		if (!ask_again) {
			lobby_count = directory_lobbies(browsing, plat_unix_time(), title, lobbies, LOBBIES);
			page = 0;
		}
		ask_again = 0;
		// Nobody hosts: said once each time the game is started, and only when it is known. The list has had time
		// to come in, and nobody is in the game's shared lobby either, where hosts that are not listed would be
		// (xenia, and consoles that cannot tell a host from a search).
		if (lobby_count == 0 && nobody_told_title != title && now - list_since_ms >= LIST_SETTLE_MS && joined &&
			lobby_listening && room_relays_up(joined) && !room_members_seen(joined)) {
			const char *const OK[] = { str(STR_Button_OK) };
			if (!ask_choice("Silta360", str(STR_Box_NobodyHosts), OK, 1)) {
				asking = NOBODY;
				asked_title = title;
				nobody_told_title = title;
			}
		}
		if (lobby_count == 1) {
			lobby_enter(title, lobbies[0].code, lobbies[0].label, 0);
			if (joined)
				say(STR_Notify_JoinedHostedLobby, NULL);
		} else if (lobby_count > 1) {
			if (lobbies_ask(lobbies, lobby_count, &page, shown)) {
				// The system is still closing a dialog, or shows one of its own: asked again in a moment.
				quiet_until_ms = now + RETRY_MS;
				ask_again = 1;
				asked_title = title;
			} else {
				asking = LOBBY;
				asked_title = title;
			}
		}
	}
	lobby_hold = asking != NOTHING || now < quiet_until_ms || (hosting && !lobby_own && !in_someones) || left;
}

// A visit to a game's lobby is for that game: it is left when the game, once started, ends. The game is the one
// the lobby's name gives; the app the visit was asked from is some other title.
static void visit_tick(void)
{
	static const char PREFIX[] = "Silta360 lobby ";
	if (!room_visit || strncmp(room_name, PREFIX, sizeof PREFIX - 1))
		return;
	uint32_t game = 0;
	for (int i = 0; i < 8; i++) {
		const char c = room_name[sizeof PREFIX - 1 + i];
		const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (digit < 0)
			return;
		game = game << 4 | (uint32_t)digit;
	}
	const uint32_t title = running_title();
	if (title == game) {
		visit_title = game;
		return;
	}
	if (visit_title != game)
		return; // The game has not been started yet.
	plat_log("main: the visit is over: the game ended");
	room_visit = 0;
	visit_title = 0;
	room_name[0] = 0;
	leave();
	say(STR_Notify_LeftGameEnded, NULL);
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
	if (command[0] != 'j' && command[0] != 'l' && command[0] != 'a' && command[0] != 'r' && command[0] != 'n' && command[0] != 'i' && command[0] != 'b' && command[0] != 'v' && command[0] != 'g' && command[0] != 'm')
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
	static silta_state_t copy; // too large for the caller's stack to be asked for it
	static volatile uint32_t copying;
	if (!out || bytes < 4)
		return SILTA_REQUEST_BAD;
	if (!__sync_bool_compare_and_swap(&copying, 0, 1))
		return SILTA_REQUEST_BUSY;
	for (;;) {
		const uint32_t before = state_sequence;
		if (!(before & 1)) {
			copy = state_now;
			__sync_synchronize();
			if (state_sequence == before)
				break;
		}
	}
	// As much as the caller has room for: its build may know fewer fields, or more.
	memset(out, 0, bytes);
	memcpy(out, &copy, bytes < sizeof copy ? bytes : sizeof copy);
	__sync_lock_release(&copying);
	return 0;
}

silta_control_table silta_control = { SILTA_CONTROL_MAGIC, 0, SILTA_CONTROL_VERSION, control_request,
	control_state };

static void state_publish(void)
{
	static silta_state_t next;
	memset(&next, 0, sizeof next);
	next.bytes = sizeof next;
	next.in_room = joined != NULL && !lobby_listening;
	// In no room the relays the list of games is read from are the ones in use: 0 there would read as a fault.
	next.relays_up = joined ? (uint32_t)room_relays_up(joined) : browsing ? (uint32_t)directory_relays_up(browsing) : 0;
	int relay_count = 0;
	const char *const *const relay_names = relays_in_use(&relay_count);
	next.relays = (uint32_t)relay_count;
	for (int i = 0; i < relay_count && i < SILTA_RELAYS; i++)
		strcpy(next.relay[i], relay_names[i]);
	next.peers = joined ? (uint32_t)room_connected(joined) : 0;
	next.frames_out = bridge.out;
	next.frames_in = bridge.in;
	next.frames_dropped = bridge.dropped;
	next.clock_from_network = (uint32_t)clock_set;
	next.unix_time = (uint32_t)plat_unix_time();
	next.automatic = automatic;
	next.notice_seen = notice_seen;
	strcpy(next.version, SILTA_VERSION);
	memcpy(next.update, update_latest, sizeof next.update);
	_Static_assert(sizeof next.language == sizeof language_picked, "control.h");
	memcpy(next.language, language_picked, sizeof next.language);
	{
		uint64_t ids[1];
		next.unreachable = joined && !lobby_listening ? (uint32_t)room_unreachable(joined, ids, 0) : 0;
	}
	next.in_lobby = in_lobby && !lobby_listening;
	next.title_id = running_title();
	strcpy(next.room, room_name);
	next.host_watch = (uint32_t)host_watching();
	next.hosting = (uint32_t)host_hosting();
	next.lobby_number = in_lobby ? lobby_number : 0;
	strcpy(next.lobby_code, lobby_code);
	strcpy(next.lobby_label, lobby_label);
	next.lobby_own = (uint32_t)lobby_own;
	next.notifications = notifications;
	next.guide_menu = guide_menu;
	next.guide_menu_known = 1;
	if (browsing) {
		static directory_game games[SILTA_GAMES];
		const int64_t now = plat_unix_time();
		const int count = directory_games(browsing, now, games, SILTA_GAMES);
		next.browsing = 1;
		next.game_count = (uint32_t)count;
		for (int i = 0; i < count; i++) {
			next.game[i].title_id = games[i].title;
			next.game[i].players = games[i].players;
			next.game[i].hosting = (uint32_t)games[i].hosting;
			next.game[i].age_seconds = now > games[i].at ? (uint32_t)(now - games[i].at) : 0;
			next.game[i].lobby = games[i].lobby;
			next.game_counted[i] = (uint32_t)games[i].counted;
			strncpy(next.game[i].name, games[i].name, sizeof next.game[i].name - 1);
			strcpy(next.game_code[i], games[i].code);
			strcpy(next.game_label[i], games[i].label);
		}
	}
	if (joined && !lobby_listening) {
		static room_peer peers[SILTA_PEERS];
		const int count = room_peers(joined, peers, SILTA_PEERS);
		next.peer_count = (uint32_t)count;
		for (int i = 0; i < count && i < SILTA_PEERS; i++) {
			next.peer[i].id_high = (uint32_t)(peers[i].id >> 32);
			next.peer[i].id_low = (uint32_t)peers[i].id;
			next.peer[i].connected = (uint32_t)peers[i].connected;
			strncpy(next.peer[i].path, peers[i].path, sizeof next.peer[i].path - 1);
			strncpy(next.peer_name[i], peers[i].name, sizeof next.peer_name[i] - 1);
		}
	}
	state_sequence++;
	__sync_synchronize();
	state_now = next;
	__sync_synchronize();
	state_sequence++;
}

#ifdef SILTA_DEV_PORT
static int ask_testing;

static void ask_test_tick(void)
{
	char text[80] = "";
	const int answer = ask_testing ? ask_poll(text, sizeof text) : ASK_PENDING;
	if (answer == ASK_PENDING)
		return;
	ask_testing = 0;
	plat_log("main: test dialog answered: %d \"%s\"", answer, text);
}
#endif

// One command, from an app or from the development port. 0 for the one that unloads the plugin.
static int execute(const char *command)
{
	if (command[0] != 'b')
		plat_log("main: command %s", command[0] == 'j' ? "j" : command);
	if (command[0] == 'q') {
		// Unloading with a system function still pointing here would crash the console at its next call.
		if (ask_waiting()) {
			plat_log("main: staying: a question of the plugin's is on screen");
			return 1;
		}
		const int was_watching = host_watching();
		if (host_watch_stop() | emulator_watch_stop()) {
			plat_log("main: staying: other software has changed the watched system calls since");
			return 1;
		}
		if (was_watching)
			plat_log("main: unloaded; restart the console before loading a different build (see docs/reload-crash.md)");
		browse_stop();
		leave();
		return 0;
	}
	if (command[0] == 's')
		report(joined);
	if (command[0] == 'j' || command[0] == 'v')
		emulator_take_over(); // A room needs the console's own network, which an emulator holding the callbacks cuts off.
#ifdef SILTA_DEV_PORT
	if (command[0] == 'U' && command[1] == ' ') { // Development: as if the release page had redirected to this.
		const int newer = update_newer(command + 2, SILTA_VERSION, update_latest);
		plat_log("main: update check (development): %s", newer ? "newer release" : "nothing newer");
		if (newer)
			update_state = 2;
	}
#endif
	if (command[0] == 'T') { // Development: the running game's name as the directory would give it.
		char name[DIRECTORY_NAME_BYTES];
		title_name(running_title(), name, sizeof name);
		plat_log("main: title %08X is named \"%s\"", (unsigned)running_title(), name);
	}
#ifdef SILTA_DEV_PORT
	if (command[0] == 'M') { // Development: a system message box from the plugin, over whatever runs.
		static const char *const BUTTONS[] = { "Lobby 1 (5 players)", "Lobby 2 (2 players)", "More" };
		plat_log("main: test box: %d", ask_choice("Silta360", "Which lobby do you want to search?", BUTTONS, 3));
		ask_testing = 1;
	}
	if (command[0] == 'X') { // Development: the running game counts as this title, in hex; 0 for its own.
		dev_title = 0;
		for (const char *at = command + 2; command[1] && *at; at++)
			dev_title = dev_title << 4 | (uint32_t)(*at <= '9' ? *at - '0' : (*at & 0xDF) - 'A' + 10);
		plat_log("main: test title %08X", (unsigned)dev_title);
	}
	if (command[0] == 'H') // Development: the game hosts (1), does not (0), or as the plugin sees it (-).
		dev_hosting = command[1] && command[2] == '1' ? 1 : command[1] && command[2] == '0' ? 0 : -1;
	if (command[0] == 'E' && command[1]) { // Development: original Xbox games carried (1) or left alone (0). Before the game starts.
		emulator.carry = command[2] == '1';
		plat_log("main: original Xbox games carried: %d", (int)emulator.carry);
	}
	if (command[0] == 'F' && command[1] == ' ') { // Development: the game id in an original Xbox executable at this path.
		static char name[64];
		uint32_t version = 0;
		const uint32_t id = xbox_executable(command + 2, &version, name, sizeof name);
		plat_log("main: test file %s: game %08X version %u \"%s\", network library %d", command + 2, (unsigned)id,
			(unsigned)version, name, xbox_executable_networked());
	}
	if (command[0] == 'S') // Development: as if the game had sent a System Link search.
		bridge.link_seen++;
	if (command[0] == 'G' && command[1] == ' ') { // Development: this text in a message box and in a notification.
		const char *const OK[] = { str(STR_Button_OK) };
		plat_log("main: test text: box %d", ask_choice("Silta360", command + 2, OK, 1));
		notify_logged(command + 2, "(test text)");
		ask_testing = 1;
		return 1;
	}
	if (command[0] == 'Y' && command[1] == ' ') { // Development: "Y HEX COUNT", that many characters from HEX on in
		// a message box, a bar after each, to see on a screenshot which ones the system's font draws.
		static char sheet[ASK_TEXT_CHARS * 4];
		const char *const OK[] = { str(STR_Button_OK) };
		uint32_t first = 0, count = 0, length = 0;
		const char *at = command + 2;
		for (; *at && *at != ' '; at++)
			first = first << 4 | (uint32_t)(*at <= '9' ? *at - '0' : (*at & 0xDF) - 'A' + 10);
		for (; *at; at++)
			if (*at != ' ')
				count = count * 10 + (uint32_t)(*at - '0');
		for (uint32_t i = 0; i < count && i < ASK_TEXT_CHARS / 2 - 1; i++) {
			const uint32_t c = first + i;
			if (c < 0x800) {
				sheet[length++] = (char)(0xC0 | c >> 6);
			} else {
				sheet[length++] = (char)(0xE0 | c >> 12);
				sheet[length++] = (char)(0x80 | (c >> 6 & 0x3F));
			}
			sheet[length++] = (char)(0x80 | (c & 0x3F));
			sheet[length++] = '|';
		}
		sheet[length] = 0;
		plat_log("main: test sheet from %u: box %d", (unsigned)first, ask_choice("Silta360", sheet, OK, 1));
		ask_testing = 1;
		return 1;
	}
	if (command[0] == 'K') { // Development: the system keyboard from the plugin.
		plat_log("main: test keyboard: %d", ask_text("Silta360", "Name your lobby", "My lobby"));
		ask_testing = 1;
	}
#endif
	if (command[0] == 'd') {
		plat_xenon_log_file(0);
		ice_set_debug(1);
	}
	if (command[0] == 't') {
		const uint64_t start = plat_ms();
		int count = 0;
		const char *const first = relays_in_use(&count)[0];
		ws *socket = ws_open(first, 15000);
		plat_log("main: %s: %s after %u ms", first, socket ? ws_suite(socket) : "FAILED",
			(unsigned)(plat_ms() - start));
		if (socket)
			ws_close(socket);
		report(joined);
	}
	// A room set by command is kept: the plugin is in it again after the console restarts. Joining while in a
	// room moves to the new one.
	// "v" is the same for a visit: the room is not kept, and visit_tick leaves it when the game ends.
	if ((command[0] == 'j' || command[0] == 'v') && command[1] == ' ' && command[2] &&
		strlen(command + 2) < sizeof room_name) {
		room_visit = command[0] == 'v';
		visit_title = 0;
		if (joined && (in_lobby || strcmp(room_name, command + 2)))
			leave();
		strcpy(room_name, command + 2);
		settings_save();
		join();
		if (joined)
			say(STR_Notify_InRoom, room_name);
	}
	if (command[0] == 'b') {
		enum { BROWSE_MS = 90000 };
		browse_until_ms = plat_ms() + BROWSE_MS;
		if (!browsing) {
			int count = 0;
			const char *const *const urls = relays_in_use(&count);
			browsing = directory_open(urls, count);
			plat_log("main: directory: %s", browsing ? "opened" : "COULD NOT BE OPENED");
		}
	}
	if (command[0] == 'n' && command[1] == ' ') {
		notifications = command[2] == '1';
		settings_save();
	}
	// The menu behind the Guide button pressed twice, on or off, kept.
	if (command[0] == 'm' && command[1] == ' ') {
		guide_menu = command[2] == '1';
		settings_save();
	}
#ifdef SILTA_DEV_PORT
	if (command[0] == 'm' && !command[1]) // Development: as if the Guide button had been pressed twice.
		guide_owed_ms = plat_ms();
#endif
	// The player closed the notice in an app.
	if (command[0] == 'i' && command[1] == ' ') {
		notice_seen = command[2] == '1';
		settings_save();
	}
	// Automatic lobbies on or off, kept.
	if (command[0] == 'a' && command[1] == ' ') {
		automatic = command[2] == '1';
		settings_save();
	}
	// Relays: "r URL" adds one, "r" alone goes back to the built-in ones. A room the plugin is in is joined anew.
	if (command[0] == 'r') {
		const int changed = command[1] == ' ' ? !relay_add(command + 2) : command[1] == 0;
		if (command[1] == 0)
			own_relay_count = 0;
		plat_log("main: relays: %s, %d of the player's own", changed ? "changed" : "REFUSED", own_relay_count);
		if (changed) {
			browse_stop(); // Its connections are to the relays as they were.
			settings_save();
			if (joined) {
				leave();
				join();
			}
		}
	}
	// "g CODE" picks the language, "g" goes back to the console's.
	if (command[0] == 'g' && (!command[1] || command[1] == ' ')) {
		const char *const code = command[1] ? command + 2 : "";
		if (strlen(code) < sizeof language_picked) {
			strcpy(language_picked, code);
			settings_save();
			language_load();
		}
	}
	if (command[0] == 'l') {
		room_visit = 0;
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

// --- The Guide button pressed twice opens the plugin's own menu ---
//
// The first press opens the Guide and the second closes it, as ever. The system says whether its interface is up
// and whether the Guide button brought it up. The pads are read the way the system itself reads them, from the
// input driver with each pad's device handle: the reading apps get has the Guide button taken out, and the one
// system callers get starts a quarter of a second after the Guide came up. The button pressed again within DOUBLE_MS of the Guide coming up is the double press; the Guide then
// closes by itself, which takes it about two seconds from when it came up, and the menu is shown after it.
// A press is over in a tenth of a second, so the button has a thread of its own that does nothing else: the
// plugin's command loop can be busy for longer than that.
static volatile uint32_t guide_pressed_twice, guide_stop, guide_running;

static void guide_poll(void)
{
	enum { ORDINAL_BY_GUIDE = 0x2EA, ORDINAL_DEVICE = 0x208, ORDINAL_READ = 0x1E6, GUIDE = 0x0400, PADS = 4, DOUBLE_MS = 700,
		CLOSED_MS = 5000 };
	static uint32_t (*by_guide)(void);
	static int32_t (*device_of)(uint32_t user, uint32_t kind, uint32_t *device);
	static int32_t (*read_pad)(uint32_t device, uint32_t *packet, void *pad, uint32_t *fresh);
	static int looked, up, counted, released, pressed;
	static uint64_t up_ms;
	if (!looked) {
		HANDLE xam = 0, kernel = 0;
		void *flag = NULL, *device = NULL, *read = NULL;
		looked = 1;
		if (XexGetModuleHandle("xam.xex", &xam) == 0 && XexGetModuleHandle("xboxkrnl.exe", &kernel) == 0 &&
			NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_BY_GUIDE, &flag)) &&
			NT_SUCCESS(XexGetProcedureAddress(xam, ORDINAL_DEVICE, &device)) &&
			NT_SUCCESS(XexGetProcedureAddress(kernel, ORDINAL_READ, &read)) && flag && device && read) {
			by_guide = (uint32_t (*)(void))flag;
			device_of = (int32_t (*)(uint32_t, uint32_t, uint32_t *))device;
			read_pad = (int32_t (*)(uint32_t, uint32_t *, void *, uint32_t *))read;
		} else {
			plat_log("main: the Guide button cannot be watched on this system");
		}
	}
	if (!guide_menu || !by_guide)
		return;
	const uint64_t now = plat_ms();
	const int active = XamIsUIActive() != 0;
	if (active && !up) {
		up = 1;
		up_ms = now;
		counted = released = pressed = 0;
	}
	if (active && !counted && now - up_ms < DOUBLE_MS && !ask_waiting() && by_guide()) {
		counted = 1;
#ifdef SILTA_DEV_PORT
		plat_log("guide: opened by the button, seen %u ms after the interface came up", (unsigned)(now - up_ms));
#endif
	}
	if (active && counted && now - up_ms < DOUBLE_MS) {
		int down = 0;
		for (uint32_t pad = 0; pad < PADS; pad++) {
			uint32_t device = 0, packet = 0, fresh = 0;
			struct {
				uint16_t buttons;
				uint8_t rest[30];
			} state;
			memset(&state, 0, sizeof state);
			if (device_of(pad, 0, &device) >= 0 && read_pad(device, &packet, &state, &fresh) >= 0 && (state.buttons & GUIDE))
				down = 1;
		}
		if (!down)
			released = 1;
		else if (released && !pressed) {
			pressed = 1;
#ifdef SILTA_DEV_PORT
			plat_log("guide: the button again, %u ms after the interface came up", (unsigned)(now - up_ms));
#endif
		}
	}
	if (!active && up) {
		up = 0;
#ifdef SILTA_DEV_PORT
		plat_log("guide: the interface went after %u ms (by the button %d, released %d, pressed again %d)",
			(unsigned)(now - up_ms), counted, released, pressed);
#endif
		if (counted && pressed && now - up_ms < CLOSED_MS)
			guide_pressed_twice = 1;
	}
}

static void guide_run(void *context)
{
	enum { POLL_MS = 20, OFF_MS = 250 };
	(void)context;
	while (!guide_stop) {
		guide_poll();
		plat_sleep(guide_menu ? POLL_MS : OFF_MS);
	}
	guide_running = 0;
}

// On the command loop's thread: starts the watch once, and takes what it saw.
static void guide_tick(void)
{
	static int tried;
	if (!tried && guide_menu) {
		tried = 1;
		guide_running = 1;
		if (plat_thread_light(guide_run, NULL)) {
			guide_running = 0;
			plat_log("main: the Guide button is not watched: no thread for it");
		}
	}
	if (guide_pressed_twice) {
		guide_pressed_twice = 0;
		guide_owed_ms = plat_ms();
	}
}

// The command loop, on a thread of its own, on hardware thread 4: hardware thread 2 gets no time while a system
// dialog waits for the player (a title update prompt as a game starts, for one).
static void control_run(void *context)
{
	enum { TICK_MS = 200, CLOCK_SOON_MS = 3000, CLOCK_LATER_MS = 20000, CLOCK_SOON_TRIES = 20, JOIN_WITHOUT_CLOCK_TRIES = 3 };
	(void)context;
	settings_load();
	language_load();
	plat_xenon_log_socket();
	roots_load(); // Before the first connection to a relay.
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
		guide_tick();
		// First, before anything that can take seconds: the emulator asks for the callbacks once.
		emulator_tick();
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
		if (running)
			visit_tick();
		if (running && started)
			update_tick();
		if (running && started) {
			xbox_blocked_tick();
			search_tick();
			named_tick();
			directory_tick(); // Before the lobby's: a host that stopped says so while its room is still there.
			lobby_tick();
		}
		if (running) {
			name_tick();
			notify_players();
			notify_unreachable();
		}
#ifdef SILTA_DEV_PORT
		ask_test_tick();
#endif
		state_publish();
	}
	callbacks(0);
	guide_stop = 1;
	for (int waited = 0; guide_running && waited < 20; waited++)
		plat_sleep(50);
#ifdef SILTA_DEV_PORT
	if (dev_socket >= 0)
		(void)NetDll_closesocket(CALLER_SYSTEM, dev_socket);
#endif
	control_done = 1;
}

static volatile int main_running, main_own_thread;
static HANDLE main_module;

static void silta_main(HANDLE module)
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
	ping_state = ping_limit_remove();
	ping_report();
	const int roots = ws_set_roots(link_roots, sizeof link_roots);
	plat_log("main: built-in roots: %s", roots ? "NONE PARSED" : "parsed");
	bridge.mutex = plat_mutex_new();
	report(NULL);

	if (plat_thread_light(control_run, NULL))
		control_done = 1;
	while (!control_done)
		plat_sleep(200);
	// Returning unloads the image. Any system function still pointing into it (host.h) must be let go first, or a
	// later call would jump into freed memory. This is the clean path; a title that is force-replaced while the
	// plugin is loaded into it, rather than loaded to persist, is why host-watching is for the persistent slot.
	if (host_watch_stop() | emulator_watch_stop())
		plat_log("main: leaving with watched system calls still hooked: other software changed them");
	if (ping_state == PING_REMOVED && !ping_limit_restore())
		plat_log("main: ping limit: put back");
	else if (ping_state == PING_REMOVED)
		plat_log("main: leaving with the ping limit still removed: it could not be put back");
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

static uint32_t main_thread(void *context)
{
	(void)context;
	silta_main(main_module);
	main_running = 0;
	return 0;
}

// The image's entry point, in place of xsdk's, which it calls first. xsdk starts plugin_main on hardware thread 2,
// and that one gets no time while a system dialog waits for the player: a plugin loaded then would start only
// once the dialog was closed. So the work is started here on a thread of hardware thread 4, and plugin_main only
// waits for it, since its return unloads the image.
uint32_t xsdk_plugin_entry(HANDLE module, uint32_t reason, void *reserved);

static volatile int main_fallback;

uint32_t silta_entry(HANDLE module, uint32_t reason, void *reserved)
{
	enum { ATTACH = 1, STACK_BYTES = 64 * 1024, SYSTEM_THREAD = 2, HARDWARE_THREAD = 4 };
	if (reason != ATTACH)
		return xsdk_plugin_entry(module, reason, reserved);
	main_module = module;
	main_running = main_own_thread = 1;
	// xsdk's part first: it sets up what its log needs.
	const uint32_t result = xsdk_plugin_entry(module, reason, reserved);
	HANDLE thread = 0;
	uint32_t id = 0;
	if (result && NT_SUCCESS(ExCreateThread(&thread, STACK_BYTES, &id, NULL, (void *)main_thread, NULL,
			SYSTEM_THREAD | 1u << (24 + HARDWARE_THREAD))))
		(void)NtClose(thread);
	else
		main_fallback = 1; // Then plugin_main does the work, as before.
	return result;
}

void plugin_main(HANDLE module)
{
	const int64_t interval = -10000ll * 200;
	while (main_running) {
		if (main_fallback) {
			silta_main(module);
			return;
		}
		(void)KeDelayExecutionThread(0, 0, &interval);
	}
	// The other thread is past its last line of ours; a moment for it to be out of the image altogether.
	for (int i = 0; i < 5; i++)
		(void)KeDelayExecutionThread(0, 0, &interval);
}
