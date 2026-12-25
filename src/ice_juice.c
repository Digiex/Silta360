#include "ice.h"

#include <stdlib.h>

#include <string.h>

#include "plat.h"

#include "juice/juice.h"

struct ice {
	juice_agent_t *agent;
	ice_handlers handlers;
	void *context;
	char stun_host[128];
};

static void state_changed(juice_agent_t *agent, juice_state_t state, void *user)
{
	ice *connection = user;
	(void)agent;
	if (state == JUICE_STATE_CONNECTED || state == JUICE_STATE_COMPLETED)
		connection->handlers.state(connection->context, 1);
	else if (state == JUICE_STATE_FAILED)
		connection->handlers.state(connection->context, 0);
}

static void gathering_done(juice_agent_t *agent, void *user)
{
	ice *connection = user;
	char description[JUICE_MAX_SDP_STRING_LEN];
	if (juice_get_local_description(agent, description, sizeof description) < 0)
		connection->handlers.state(connection->context, 0);
	else
		connection->handlers.gathered(connection->context, description);
}

static void received(juice_agent_t *agent, const char *data, size_t size, void *user)
{
	ice *connection = user;
	(void)agent;
	connection->handlers.data(connection->context, (const uint8_t *)data, size);
}

static int ice_debug;
static void log_line_forward(juice_log_level_t level, const char *message);

// Every libjuice message into the log, for finding out why a connection drops.
void ice_set_debug(int on)
{
	ice_debug = on;
	juice_set_log_handler(log_line_forward);
	juice_set_log_level(on ? JUICE_LOG_LEVEL_DEBUG : JUICE_LOG_LEVEL_WARN);
}

static void log_line(juice_log_level_t level, const char *message)
{
	if (level >= JUICE_LOG_LEVEL_WARN || ice_debug)
		plat_log("ice: %s", message);
}

ice *ice_start(uint16_t port, const char *stun_host, uint16_t stun_port, const char *remote, ice_handlers handlers,
	void *context)
{
	static int once;
	if (!once) {
		once = 1;
		juice_set_log_handler(log_line);
#ifdef _WIN32
		if (getenv("SILTA_ICE_DEBUG")) {
			ice_debug = 1;
			juice_set_log_level(JUICE_LOG_LEVEL_DEBUG);
		}
#endif
	}
	ice *connection = plat_alloc(sizeof *connection);
	if (!connection)
		return NULL;
	connection->handlers = handlers;
	connection->context = context;
	juice_config_t config;
	memset(&config, 0, sizeof config);
	config.concurrency_mode = JUICE_CONCURRENCY_MODE_MUX;
	config.local_port_range_begin = config.local_port_range_end = port;
	if (stun_host && *stun_host && strlen(stun_host) < sizeof connection->stun_host) {
		strcpy(connection->stun_host, stun_host);
		config.stun_server_host = connection->stun_host;
		config.stun_server_port = stun_port;
	}
#ifdef _WIN32
	// For tests on a PC with two networks: the address of the one ICE is to use.
	config.bind_address = getenv("SILTA_BIND");
#endif
	config.cb_state_changed = state_changed;
	config.cb_gathering_done = gathering_done;
	config.cb_recv = received;
	config.user_ptr = connection;
	connection->agent = juice_create(&config);
	if (connection->agent && remote &&
		(juice_set_remote_description(connection->agent, remote) < 0 ||
			juice_set_remote_gathering_done(connection->agent) < 0)) {
		juice_destroy(connection->agent);
		connection->agent = NULL;
	}
	if (connection->agent && juice_gather_candidates(connection->agent) < 0) {
		juice_destroy(connection->agent);
		connection->agent = NULL;
	}
	if (!connection->agent) {
		plat_free(connection);
		return NULL;
	}
	return connection;
}

int ice_answer(ice *connection, const char *remote)
{
	if (juice_set_remote_description(connection->agent, remote) < 0)
		return -1;
	juice_set_remote_gathering_done(connection->agent);
	return 0;
}

int ice_send(ice *connection, const void *data, size_t bytes)
{
	return juice_send(connection->agent, data, bytes) == JUICE_ERR_SUCCESS ? 0 : -1;
}

static const char *kind(const char *candidate)
{
	const char *at = strstr(candidate, " typ ");
	return at ? at + 5 : "unknown";
}

void ice_path(ice *connection, char *out, size_t size)
{
	char local[JUICE_MAX_CANDIDATE_SDP_STRING_LEN], remote[JUICE_MAX_CANDIDATE_SDP_STRING_LEN];
	out[0] = 0;
	if (juice_get_selected_candidates(connection->agent, local, sizeof local, remote, sizeof remote) == 0) {
		const char *a = kind(local), *b = kind(remote);
		plat_format(out, size, "%.*s to %.*s", (int)strcspn(a, " \r\n"), a, (int)strcspn(b, " \r\n"), b);
	}
}

void ice_stop(ice *connection)
{
	if (!connection)
		return;
	juice_destroy(connection->agent);
	plat_free(connection);
}

static void log_line_forward(juice_log_level_t level, const char *message)
{
	log_line(level, message);
}
