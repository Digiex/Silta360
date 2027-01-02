// How an app on the same console talks to the loaded plugin. The plugin holds one control table in its image; an
// app finds the plugin's module, searches the image for the table and calls through it. siltaload.dll does that
// for apps (silta_request, silta_state). Nothing here crosses the network.
#ifndef SILTA_CONTROL_H
#define SILTA_CONTROL_H

#include <stdint.h>

enum {
	SILTA_CONTROL_VERSION = 1,
	SILTA_ROOM_NAME_BYTES = 80,
	SILTA_REQUEST_BYTES = 96,
	SILTA_NOT_LOADED = -10, // no plugin, or one without a table of this version
	SILTA_REQUEST_BUSY = -11, // the request before this one hasn't been taken yet; try again shortly
	SILTA_REQUEST_BAD = -12,
	SILTA_PEERS = 8,
	SILTA_RELAYS = 4,
	SILTA_RELAY_BYTES = 64,
	SILTA_GAMES = 8,
	SILTA_GAME_NAME_BYTES = 40,
	SILTA_CODE_BYTES = 8,
	SILTA_LABEL_BYTES = 32,
};

// One other member of the room.
typedef struct {
	uint32_t id_high, id_low; // its id in the room, which changes whenever it joins
	uint32_t connected; // 1 connected, 0 still connecting
	char path[20]; // once connected, how: the kinds of the two addresses, "host to host" on one network,
	               // "srflx to srflx" across the internet
} silta_peer_t;

// What the plugin is doing, as of at most a quarter of a second ago. 32-bit fields, most significant byte first.
// A plugin and an app's siltaload.dll can be of different builds: new fields go at the end, and a change to the
// ones here needs a new SILTA_CONTROL_VERSION. An app that knows fewer fields gets the ones it has room for; one
// that knows more finds from |bytes| which the plugin filled in, the rest being zero.
// A title from the public directory of hosted games. The name is a stranger's text: show it, do nothing else
// with it.
typedef struct {
	uint32_t title_id;
	uint32_t players; // in the lobbies of hosts that are there now
	uint32_t hosting; // 1 while a host is there now
	uint32_t age_seconds; // since it was last hosted
	uint32_t lobby; // which of its lobbies to join: the first with a host in it now
	char name[SILTA_GAME_NAME_BYTES]; // UTF-8, "" when its hosts gave none
} silta_game_t;

typedef struct {
	uint32_t bytes; // of this structure as the plugin knows it
	uint32_t in_room; // 1 while the plugin is in a room
	uint32_t relays_up;
	uint32_t relays;
	uint32_t peers; // connected directly
	uint32_t frames_out;
	uint32_t frames_in;
	uint32_t frames_dropped;
	uint32_t clock_from_network; // 1 once the time came from the network
	uint32_t unix_time; // the plugin's clock
	uint32_t automatic; // 1 when automatic lobbies are on
	uint32_t in_lobby; // 1 while the room it is in is a game's automatic lobby
	uint32_t title_id; // the running game, 0 for none
	char room[SILTA_ROOM_NAME_BYTES]; // the kept room's name, "" for none
	uint32_t host_watch; // 1 when the plugin can tell that a game here hosts
	uint32_t hosting; // 1 while a game here hosts a System Link session
	uint32_t lobby_number; // which of the game's lobbies, from 1; above 1 when the ones before were full
	uint32_t peer_count; // members being connected to or connected; the first SILTA_PEERS of them follow
	silta_peer_t peer[SILTA_PEERS];
	char relay[SILTA_RELAYS][SILTA_RELAY_BYTES]; // the player's own relays, or the first built-in ones; "" for none
	uint32_t notifications; // 1 when the plugin shows the system's pop-up notifications
	uint32_t browsing; // 1 while the plugin reads the public directory of hosted games
	uint32_t game_count; // how many of |game| are filled in, the latest hosted first
	silta_game_t game[SILTA_GAMES];
	uint32_t game_counted[SILTA_GAMES]; // 1 when that game's players were counted in its lobby, not taken from hosts
	// A row of |game| that is one host's own lobby has its code here, and the name its host typed: a stranger's
	// text. Its room is "Silta360 lobby TITLE CODE". "" for a row of a game's shared lobbies.
	char game_code[SILTA_GAMES][SILTA_CODE_BYTES];
	char game_label[SILTA_GAMES][SILTA_LABEL_BYTES];
	char lobby_code[SILTA_CODE_BYTES]; // the host's own lobby the plugin is in, "" for none
	char lobby_label[SILTA_LABEL_BYTES];
	uint32_t lobby_own; // 1 when that lobby was opened by the game here
	// What each of |peer| calls itself: its gamertag as it sent it, unproven, a stranger's text. "" when it sent
	// none (not heard yet, or a member that sends none).
	char peer_name[SILTA_PEERS][16];
	// 1 once the player has closed the notice of what automatic lobbies share. Until then automatic lobbies do
	// nothing, whatever |automatic| says.
	uint32_t notice_seen;
	// Members of the room a direct connection could not be made with, and that are still there.
	uint32_t unreachable;
	// This build's version, and the newer release's when the check at start found one ("" when not).
	char version[16], update[16];
	// The language picked with "g", "" for the console's. A plugin without this field takes no "g" from an app.
	char language[12];
	// 1 when the Guide button pressed twice opens the plugin's menu. guide_menu_known is 1 from every plugin that
	// has the menu: one without it takes no "m" from an app.
	uint32_t guide_menu, guide_menu_known;
	// New fields go here.
} silta_state_t;

// Requests are these one-line commands, and no others: "j ROOM" joins and keeps the room ROOM, "v ROOM"
// joins it for a visit (not kept over a restart, and a game's lobby is left when that game ends), "l" leaves and
// forgets it, "a 1" and "a 0" turn automatic lobbies on and off, "i 1" says the player closed the notice (and "i 0" that it
// is owed again), "r URL" adds a relay to use in place of the
// built-in ones (up to four, kept), "r" goes back to the built-in ones, "n 1" and "n 0" turn the pop-up
// notifications on and off, "m 1" and "m 0" the menu behind the Guide button pressed twice, "g CODE" picks the language of the plugin's texts and "g" goes back to the console's,
// "b" reads the public directory of hosted games for the next 90 seconds (ask again
// to go on).
// They are taken in order, one at a time, by the plugin's own thread.
typedef struct {
	char magic[16];
	uint32_t self; // the table's own address
	uint32_t version;
	int32_t (*request)(const char *command);
	int32_t (*state)(silta_state_t *out, uint32_t bytes);
} silta_control_table;

#define SILTA_CONTROL_MAGIC { 'S', 'i', 'l', 't', 'a', '3', '6', '0', ' ', 'c', 'o', 'n', 't', 'r', 'o', 'l' }

#endif
