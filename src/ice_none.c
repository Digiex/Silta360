// No ICE yet: every start fails, so a room built with this reaches the relays and trades hellos, nothing more.
#include "ice.h"

ice *ice_start(uint16_t port, const char *stun_host, uint16_t stun_port, const char *remote, ice_handlers handlers,
	void *context)
{
	(void)port;
	(void)stun_host;
	(void)stun_port;
	(void)remote;
	(void)handlers;
	(void)context;
	return NULL;
}

int ice_answer(ice *connection, const char *remote)
{
	(void)connection;
	(void)remote;
	return -1;
}

int ice_send(ice *connection, const void *data, size_t bytes)
{
	(void)connection;
	(void)data;
	(void)bytes;
	return -1;
}

void ice_path(ice *connection, char *out, size_t size)
{
	(void)connection;
	if (size)
		out[0] = 0;
}

void ice_stop(ice *connection)
{
	(void)connection;
}

// (With no libjuice there is no shim either; main_xenon.c asks for its thread count.)
