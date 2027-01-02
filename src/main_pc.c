// silta ROOM [ADDRESS] [SECONDS]: joins a room from a PC, for development. Without an address it only reports
// peers and the frames they send. With one it carries System Link frames for whatever sends them tagged to UDP
// port 36021 and takes tagged frames on its port 36020; with SILTA_TUNNEL that is a xenia instance on this PC.
// With SILTA_RAW=OWN:THEIR the frames are whole Ethernet frames with no tag, one per datagram, between UDP port
// OWN here and port THEIR on the address: what an original Xbox emulator's UDP network mode sends (in xemu,
// bind_addr = ADDRESS:THEIR and remote_addr = this PC:OWN). Only its System Link frames go to the room.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>

#include "directory.h"
#include "plat.h"
#include "relay.h"
#include "room.h"
#include "texts.h"
#include "update.h"
#include "ws.h"

void plat_win_start(const char *log_path);

enum { HELPER_PORT = 36021, CONSOLE_PORT = 36020, MACS = 32 };

static struct {
	room *room;
	SOCKET udp;
	struct sockaddr_in console;
	int has_console;
	int raw; // Frames have no tag: an original Xbox emulator is on the other end.
	CRITICAL_SECTION section;
	struct {
		uint8_t mac[6];
		uint64_t peer;
	} macs[MACS];
	int mac_count;
	volatile LONG from_peers, to_peers, from_peer_bytes, to_peer_bytes, directed_out, flooded_out;
} helper;

static void on_frame(void *context, uint64_t peer, const uint8_t *data, size_t bytes)
{
	(void)context;
	if (bytes < 14 || bytes > 1514)
		return;
	InterlockedIncrement(&helper.from_peers);
	InterlockedExchangeAdd(&helper.from_peer_bytes, (LONG)bytes);
	// Whoever a hardware address was last heard from gets the frames sent to it.
	EnterCriticalSection(&helper.section);
	int slot = -1;
	for (int i = 0; i < helper.mac_count && slot < 0; i++)
		if (!memcmp(helper.macs[i].mac, data + 6, 6))
			slot = i;
	if (slot < 0 && helper.mac_count < MACS)
		slot = helper.mac_count++;
	if (slot >= 0) {
		memcpy(helper.macs[slot].mac, data + 6, 6);
		helper.macs[slot].peer = peer;
	}
	LeaveCriticalSection(&helper.section);
	if (helper.has_console) {
		char packet[4 + 1514] = { 'X', 'E', 'S', 'L' };
		memcpy(packet + 4, data, bytes);
		const int skip = helper.raw ? 4 : 0;
		sendto(helper.udp, packet + skip, (int)bytes + 4 - skip, 0, (const struct sockaddr *)&helper.console,
			sizeof helper.console);
	}
}

// A System Link frame of an original Xbox game: IPv4, UDP, from the address those games send from, 0.0.0.1.
static int system_link(const uint8_t *frame, size_t bytes)
{
	return bytes >= 14 + 20 + 8 && frame[12] == 0x08 && frame[13] == 0x00 && (frame[14] >> 4) == 4 &&
		frame[23] == 17 && !memcmp(frame + 26, "\0\0\0\1", 4);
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
	EnterCriticalSection(&helper.section);
	for (int i = 0; i < helper.mac_count; i++)
		if (helper.macs[i].peer == peer)
			helper.macs[i--] = helper.macs[--helper.mac_count];
	LeaveCriticalSection(&helper.section);
}

// The built-in relays, or for tests those in SILTA_RELAY, with spaces between.
static const char *const *relay_list(int *count)
{
	static char text[1000];
	static const char *list[RELAY_LIST];
	const char *own = getenv("SILTA_RELAY");
	*count = RELAY_DEFAULTS;
	if (!own || strlen(own) >= sizeof text)
		return relay_defaults;
	if (getenv("SILTA_RELAY_FAST"))
		relay_rest_ms = 8000, relay_steady_ms = 4000;
	*count = 0;
	for (char *url = strtok(strcpy(text, own), " "); url && *count < RELAY_LIST; url = strtok(NULL, " "))
		list[(*count)++] = url;
	return list;
}

// silta --strings FILE|- [PICKED LANGUAGE COUNTRY]: every text as a language file gives it, with A and B for its
// placeholders, as UTF-8 and as 16-bit units; then the languages looked for. For tests.
static int strings_mode(int argc, char **argv)
{
	static char data[64 * 1024 + 1];
	FILE *file = argc > 2 && strcmp(argv[2], "-") ? fopen(argv[2], "rb") : NULL;
	const size_t bytes = file ? fread(data, 1, sizeof data - 1, file) : 0;
	if (file)
		fclose(file);
	printf("taken %d of %d\n", str_use(bytes ? data : NULL, (uint32_t)bytes), (int)STR_COUNT);
	for (int id = 0; id < STR_COUNT; id++) {
		char text[600], tight[24];
		uint16_t wide[300];
		uint32_t units = 0;
		(void)str_format(text, sizeof text, str(id), "A", "B");
		const uint32_t cut = str_format(tight, sizeof tight, str(id), "A", "B");
		str_widen(wide, 299, text);
		while (wide[units])
			units++;
		printf("%d|%u|%u|%s|%s\n", id, (unsigned)units, (unsigned)cut, text, tight);
	}
	if (argc > 5) {
		char found[STRINGS_CANDIDATES][STRINGS_CODE_BYTES];
		const int count = str_candidates(argv[3], (uint32_t)atoi(argv[4]), (uint32_t)atoi(argv[5]), found);
		printf("candidates");
		for (int i = 0; i < count; i++)
			printf(" %s", found[i]);
		printf("\n");
	}
	return 0;
}

// silta --games [SECONDS] [tests]: the public directory of hosted games, as the relays hold it.
// silta --host TITLE NAME [PLAYERS] [LOBBY] [ended]: publishes an entry, for tests. TITLE is eight hex digits.
static int directory_mode(int argc, char **argv)
{
	int listed;
	const char *const *const list = relay_list(&listed);
	const int active = listed > RELAY_LIMIT ? RELAY_ACTIVE : listed;
	directory *d = directory_open(list, listed);
	if (!d)
		return 1;
	for (int waited = 0; waited < 100 && directory_relays_up(d) < active; waited++)
		Sleep(100);
	if (!strcmp(argv[1], "--host")) {
		if (argc < 4)
			return 2;
		// The name as UTF-8, whatever the console's code page: from the command line as Windows holds it.
		static char name[200];
		int wide_count = 0;
		wchar_t **const wide = CommandLineToArgvW(GetCommandLineW(), &wide_count);
		if (!wide || wide_count < 4 || !WideCharToMultiByte(CP_UTF8, 0, wide[3], -1, name, sizeof name, NULL, NULL))
			return 2;
		static char text[1500];
		buffer message = { text, 0, sizeof text, 0 };
		nostr_keys keys;
		const int ended = argc > 6 && !strcmp(argv[6], "ended");
		if (nostr_keys_generate(&keys) || directory_entry(&message, &keys, plat_unix_time(),
			(uint32_t)strtoul(argv[2], NULL, 16), name, argc > 5 ? (uint32_t)atoi(argv[5]) : 1,
			argc > 5 ? argv[5] : "", argc > 7 ? argv[7] : "", argc > 4 ? (uint32_t)atoi(argv[4]) : 1, !ended))
			return 1;
		directory_publish(d, message.text, message.length);
		printf("published to %d relays: %.*s\n", directory_relays_up(d), (int)message.length, message.text);
		Sleep(2500);
	} else if (!strcmp(argv[1], "--lobbies")) {
		if (argc < 3)
			return 2;
		Sleep((argc > 3 ? atoi(argv[3]) : 5) * 1000);
		directory_lobby lobbies[12];
		const int count = directory_lobbies(d, plat_unix_time(), (uint32_t)strtoul(argv[2], NULL, 16), lobbies, 12);
		printf("%d lobbies\n", count);
		for (int i = 0; i < count; i++)
			printf("%s  %-31s  %u players\n", lobbies[i].code, lobbies[i].label, (unsigned)lobbies[i].players);
	} else {
		directory_lists_tests = argc > 3 && !strcmp(argv[3], "tests");
		// The list is asked for all along, as an app does: that is what has the first titles' lobbies counted.
		directory_game games[16];
		int64_t now = plat_unix_time();
		int count = 0;
		for (int waited = 0; waited < (argc > 2 ? atoi(argv[2]) : 5) * 2; waited++) {
			now = plat_unix_time();
			count = directory_games(d, now, games, 16);
			Sleep(500);
		}
		printf("%d relays, %d titles\n", directory_relays_up(d), count);
		for (int i = 0; i < count; i++)
			printf("%08X  %-38s  %s, %u players%s, lobby %u%s%s%s%s, %d s ago\n", (unsigned)games[i].title,
				games[i].name, games[i].hosting ? "hosting now" : "not hosted now", (unsigned)games[i].players,
				games[i].counted ? " counted" : "", (unsigned)games[i].lobby, games[i].code[0] ? " code " : "",
				games[i].code, games[i].label[0] ? " named " : "", games[i].label, (int)(now - games[i].at));
	}
	directory_close(d);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		printf("silta ROOM [ADDRESS] [SECONDS]\nsilta --games [SECONDS] [tests]\nsilta --host TITLE NAME [PLAYERS] [LOBBY|CODE] [ended|hosting] [LOBBY NAME]\nsilta --lobbies TITLE [SECONDS]\nsilta --update [OWN VERSION]\n");
		return 2;
	}
	const char *console = argc > 2 && strcmp(argv[2], "-") ? argv[2] : NULL;
	if (!strcmp(argv[1], "--strings"))
		return strings_mode(argc, argv);
	const int update_mode = !strcmp(argv[1], "--update");
	const int seconds = argc > 3 ? atoi(argv[3]) : 0;
	plat_win_start(getenv("SILTA_LOG"));
	extern int link_debug;
	link_debug = getenv("SILTA_DEBUG") != NULL;
	InitializeCriticalSection(&helper.section);

	size_t roots_bytes = 0;
	char *roots = plat_read_file(getenv("SILTA_ROOTS") ? getenv("SILTA_ROOTS") : "cacert.pem", &roots_bytes);
	if (!roots || ws_set_roots(roots, roots_bytes + 1))
		plat_log("main: no root certificates; relays will NOT be verified");
	free(roots);
	if (update_mode) {
		// SILTA_UPDATE_LOCATION=TEXT: compare with that in place of asking the page.
		char latest[16] = "";
		const char *const own = argc > 2 ? argv[2] : SILTA_VERSION;
		const int newer = getenv("SILTA_UPDATE_LOCATION") ? update_newer(getenv("SILTA_UPDATE_LOCATION"), own, latest)
			: update_check(getenv("SILTA_UPDATE_URL") ? getenv("SILTA_UPDATE_URL") : SILTA_UPDATE_URL, own, latest);
		printf("%s: %s %s\n", own, newer < 0 ? "the page could not be asked" : newer ? "newer release" : "nothing newer", latest);
		return newer < 0;
	}
	if (!strcmp(argv[1], "--games") || !strcmp(argv[1], "--host") || !strcmp(argv[1], "--lobbies"))
		return directory_mode(argc, argv);

	helper.udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (console) {
		struct sockaddr_in any = { 0 };
		any.sin_family = AF_INET;
		any.sin_port = htons(HELPER_PORT);
		// SILTA_TUNNEL=ADDRESS: stand where xenia's LAN tunnel sends (its tunnel port on that address), so the
		// "console" is a xenia instance on this PC.
		if (getenv("SILTA_TUNNEL")) {
			any.sin_port = htons(CONSOLE_PORT);
			any.sin_addr.s_addr = inet_addr(getenv("SILTA_TUNNEL"));
		}
		unsigned own_port = 0, their_port = CONSOLE_PORT;
		if (getenv("SILTA_RAW")) {
			if (sscanf(getenv("SILTA_RAW"), "%u:%u", &own_port, &their_port) != 2 || !own_port || own_port > 65535 ||
				!their_port || their_port > 65535) {
				printf("SILTA_RAW=OWN:THEIR, two UDP ports\n");
				return 2;
			}
			any.sin_port = htons((uint16_t)own_port);
			helper.raw = 1;
		}
		if (bind(helper.udp, (const struct sockaddr *)&any, sizeof any)) {
			plat_log("main: UDP port %u is taken", (unsigned)ntohs(any.sin_port));
			return 1;
		}
		helper.console.sin_family = AF_INET;
		helper.console.sin_port = htons((uint16_t)their_port);
		helper.console.sin_addr.s_addr = inet_addr(console);
		helper.has_console = 1;
	}

	room_config config = { 0 };
	config.secret = (const uint8_t *)argv[1];
	config.secret_bytes = strlen(argv[1]);
	config.relays = relay_list(&config.relay_count);
	config.stun_host = getenv("SILTA_NO_STUN") ? NULL : "stun.cloudflare.com";
	config.stun_port = 3478;
	config.frame = on_frame;
	config.connected = on_connected;
	config.gone = on_gone;
	helper.room = room_join(&config);
	if (!helper.room)
		return 1;
	if (getenv("SILTA_NAME"))
		room_set_name(helper.room, getenv("SILTA_NAME"));
	const char *renamed = getenv("SILTA_RENAME");
	const uint64_t rename_at = plat_ms() + 30000;

	const uint64_t end = seconds ? plat_ms() + (uint64_t)seconds * 1000 : UINT64_MAX;
	uint64_t next_report = plat_ms() + 10000, next_keepalive = 0;
	DWORD wait_ms = 250;
	setsockopt(helper.udp, SOL_SOCKET, SO_RCVTIMEO, (const char *)&wait_ms, sizeof wait_ms);
	while (plat_ms() < end) {
		char packet[2048];
		const int got = console ? recv(helper.udp, packet, sizeof packet, 0) : (Sleep(250), 0);
		const int tag = helper.raw ? 0 : 4;
		if (got >= tag + 14 && got <= tag + 1514 && (helper.raw ? system_link((const uint8_t *)packet, (size_t)got)
			: !memcmp(packet, "XESL", 4))) {
			const uint8_t *frame = (const uint8_t *)packet + tag;
			const size_t bytes = (size_t)got - tag;
			uint64_t peer = 0;
			int known = 0;
			if (!(frame[0] & 1)) {
				EnterCriticalSection(&helper.section);
				for (int i = 0; i < helper.mac_count && !known; i++)
					if (!memcmp(helper.macs[i].mac, frame, 6)) {
						peer = helper.macs[i].peer;
						known = 1;
					}
				LeaveCriticalSection(&helper.section);
			}
			if (known && !room_send(helper.room, peer, frame, bytes)) {
				InterlockedIncrement(&helper.directed_out);
			} else {
				room_send_all(helper.room, frame, bytes);
				InterlockedIncrement(&helper.flooded_out);
			}
			InterlockedIncrement(&helper.to_peers);
			InterlockedExchangeAdd(&helper.to_peer_bytes, (LONG)bytes);
		}
		// A firewall lets the console's datagrams in only as answers to ours, so it hears from us every 2 s.
		// The other end drops what has no tag.
		if (console && !helper.raw && plat_ms() >= next_keepalive) {
			next_keepalive = plat_ms() + 2000;
			sendto(helper.udp, "k", 1, 0, (const struct sockaddr *)&helper.console, sizeof helper.console);
		}
		if (renamed && plat_ms() >= rename_at) {
			room_set_name(helper.room, renamed);
			renamed = NULL;
		}
		if (plat_ms() >= next_report) {
			next_report = plat_ms() + 10000;
			{
				uint64_t none[1];
				plat_log("main: members not reached: %d", room_unreachable(helper.room, none, 0));
			}
			plat_log("main: relays up %d, peers %d, frames from peers %ld (%ld bytes), from console %ld (%ld bytes; "
				"%ld to one peer, %ld to all)", room_relays_up(helper.room), room_connected(helper.room),
				helper.from_peers, helper.from_peer_bytes, helper.to_peers, helper.to_peer_bytes, helper.directed_out,
				helper.flooded_out);
		}
	}
	room_leave(helper.room);
	plat_log("main: left the room");
	return 0;
}
