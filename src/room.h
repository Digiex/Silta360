// A xenia room: peers that share a secret find each other through Nostr relays and connect with ICE.
// Each datagram between two peers is one whole Ethernet frame.
#ifndef LINK_ROOM_H
#define LINK_ROOM_H
#include <stddef.h>
#include <stdint.h>

enum { ROOM_PEERS = 16 };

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
} room_config;

room *room_join(const room_config *config);
int room_send(room *r, uint64_t peer, const uint8_t *data, size_t bytes); // 0 when handed to a connected peer.
void room_send_all(room *r, const uint8_t *data, size_t bytes);
int room_connected(room *r); // How many peers.
int room_relays_up(room *r);
void room_leave(room *r);    // Says bye, stops everything, frees the room.
#endif
