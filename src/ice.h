// One ICE connection to one peer. Backends: ice_juice.c (libjuice).
#ifndef LINK_ICE_H
#define LINK_ICE_H
#include <stddef.h>
#include <stdint.h>

typedef struct ice ice;
// All on the backend's threads.
typedef struct {
	void (*gathered)(void *context, const char *description); // The local description, complete.
	void (*state)(void *context, int connected);              // 1 connected, 0 failed.
	void (*data)(void *context, const uint8_t *data, size_t bytes);
} ice_handlers;

// |remote| is the peer's offer when answering, NULL when offering. NULL when the port is taken or the offer is bad.
ice *ice_start(uint16_t port, const char *stun_host, uint16_t stun_port, const char *remote, ice_handlers handlers,
	void *context);
int ice_answer(ice *connection, const char *remote); // The peer's answer to our offer. 0 when it parsed.
int ice_send(ice *connection, const void *data, size_t bytes);
// The kinds of the two addresses in use, like "host srflx", into |out|.
void ice_path(ice *connection, char *out, size_t size);
void ice_stop(ice *connection); // No handler runs after it returns.
#endif
