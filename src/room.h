// A xenia room: peers that share a secret find each other through Nostr relays and connect with ICE.
// Each datagram between two peers is one whole Ethernet frame.
#ifndef LINK_ROOM_H
#define LINK_ROOM_H
#include <stddef.h>
#include <stdint.h>

enum { ROOM_PEERS = 16, ROOM_NAME_BYTES = 16 };

typedef struct room room;
typedef struct {
	const uint8_t *secret; // For a test room, the room name's bytes.
	size_t secret_bytes;
	const char *const *relays;
	int relay_count;
	const char *stun_host; // NULL or empty: peers on this network only.
	uint16_t stun_port;
	// On an ICE thread.
	void (*frame)(void *context, uint64_t peer, const uint8_t *data, size_t bytes);
	// On the room's thread.
	void (*connected)(void *context, uint64_t peer, const char *path);
	void (*gone)(void *context, uint64_t peer, const char *reason);
	void *context;
	// Start by listening only: nothing is published and no one is connected to, until room_activate. Others in
	// the room cannot tell a listener is there.
	int listen;
	// This member's id; 0 for a new random one. A member that leaves and comes back under the same id is not
	// taken for someone else by itself: relays can replay its own last announcements.
	uint64_t self;
} room_config;

room *room_join(const room_config *config);
int room_send(room *r, uint64_t peer, const uint8_t *data, size_t bytes); // 0 when handed to a connected peer.
void room_send_all(room *r, const uint8_t *data, size_t bytes);
int room_connected(room *r); // How many peers.
// The peers being connected to and connected: up to |max| into |out|; how many there are.
typedef struct {
	uint64_t id;
	int connected;
	char path[24]; // Once connected: the kinds of the two addresses in use, like "host srflx".
	char name[ROOM_NAME_BYTES]; // What it calls itself, unproven; "" until heard, or for a member that sends none.
} room_peer;
int room_peers(room *r, room_peer *out, int max);
// The members a connection could not be made with, and that still announce themselves: up to |max| ids into
// |out|; how many there are. One leaves the list when it connects, says bye or has been quiet for a while.
int room_unreachable(room *r, uint64_t *out, int max);
void room_set_name(room *r, const char *name); // Told to the peers this member is connected to; "" for none.
int room_relays_up(room *r);
int room_heard(room *r);     // While listening: whether another member announced itself since the last call.
int room_members_seen(room *r); // While listening: how many members announced themselves in the last minute.
void room_activate(room *r); // Ends listening: announces and connects as a member.
// A relay message of the caller's own through the room's relay connections; it says nothing about the room.
void room_publish(room *r, const char *message, size_t length);
void room_leave(room *r);    // Says bye, stops everything, frees the room.

// Reading a room's announcements without being in it, from relay connections of the caller's own: for counting
// who is there. Nothing is sent, so the room's members cannot tell.
enum { ROOM_SIGNAL_KIND = 23360, ROOM_FRESH_SECONDS = 60, ROOM_ANNOUNCE_SECONDS = 30 };
typedef struct {
	char tag[65];    // The value of the events' "x" tag.
	uint8_t key[32];
} room_reader;
void room_reader_make(room_reader *out, const uint8_t *secret, size_t secret_bytes);
// What a relay's event of this room says: 1 a member announced itself, 0 a member said bye, -1 anything else
// (also an event that is not this room's or is too old). The member's id into |from|.
int room_reader_announcement(const room_reader *reader, const char *content, size_t content_length,
	int64_t created_at, uint64_t *from);
#endif
