// Connections to a few Nostr relays, each on its own thread, reconnecting. One subscription, any number of publishes.
#ifndef LINK_RELAY_H
#define LINK_RELAY_H
#include <stddef.h>
#include <stdint.h>

#include "util.h"

enum {
	RELAY_LIMIT = 4,  // Connections at a time.
	RELAY_ACTIVE = 3, // And with a list longer than that, of which the rest are spares.
	RELAY_LIST = 8,
	RELAY_DEFAULTS = 5,
};
// The built-in list, the same for everyone: members have to share a relay. The first three stay first, as versions up
// to 1.1.1 know only those. Each has to chain to a root in roots.h.
extern const char *const relay_defaults[RELAY_DEFAULTS];
// How long a relay that failed is left alone at first, and how long a connection lasts to count as good. For tests.
extern uint32_t relay_rest_ms, relay_steady_ms;

typedef struct relays relays;
typedef struct {
	// The REQ message to send after each connect, into |out|.
	void (*request)(void *context, buffer *out);
	// An event of the subscription, once however many relays deliver it. On a relay's thread, one call at a time.
	void (*event)(void *context, json event);
	void *context;
} relay_handlers;

// Up to RELAY_LIMIT relays are all used at once. Of a longer list, in order of preference, RELAY_ACTIVE are: one that
// fails a few times or refuses gives way to the next that is free, and is gone back to when it works again.
relays *relays_start(const char *const *urls, int count, relay_handlers handlers);
void relays_publish(relays *pool, const char *message, size_t length); // To every relay, queued for those not up.
int relays_up(relays *pool);                                          // How many are connected and deliver events.
void relays_stop(relays *pool);                                       // Waits for the threads; frees the pool.
#endif
