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
};

// What the plugin is doing, as of at most a quarter of a second ago. 32-bit fields, most significant byte first.
// A plugin and an app's siltaload.dll can be of different builds: new fields go at the end, and a change to the
// ones here needs a new SILTA_CONTROL_VERSION.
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
	// New fields go here.
} silta_state_t;

// Requests are these one-line commands, and no others: "j ROOM" joins and keeps the room ROOM, "l" leaves and
// forgets it, "a 1" and "a 0" turn automatic lobbies on and off.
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
