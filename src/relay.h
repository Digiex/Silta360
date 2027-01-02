// Connections to a few Nostr relays, each on its own thread, reconnecting. One subscription, any number of publishes.
#ifndef LINK_RELAY_H
#define LINK_RELAY_H
#include <stddef.h>

#include "util.h"

enum { RELAY_LIMIT = 4 };

typedef struct relays relays;
typedef struct {
	// The REQ message to send after each connect, into |out|.
	void (*request)(void *context, buffer *out);
	// An event of the subscription, once however many relays deliver it. On a relay's thread, one call at a time.
	void (*event)(void *context, json event);
	void *context;
} relay_handlers;

relays *relays_start(const char *const *urls, int count, relay_handlers handlers);
void relays_publish(relays *pool, const char *message, size_t length); // To every relay, queued for those not up.
int relays_up(relays *pool);                                          // How many are connected and deliver events.
void relays_stop(relays *pool);                                       // Waits for the threads; frees the pool.
#endif
