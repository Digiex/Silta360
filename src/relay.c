#include "relay.h"

#include <string.h>

#include "plat.h"
#include "ws.h"

enum { OUTBOX = 8, MESSAGE_LIMIT = 16 * 1024, SEEN = 64, PING_MS = 30000, RETRY_MS = 5000,
	ASK_FIRST_MS = 2000, ASK_MOST_MS = 300000, // Before asking again for a subscription the relay closed, doubled each time.
	ASK_STEADY_MS = 60000, // One that lasted this long starts that over.
};

typedef struct {
	relays *pool;
	char url[160];
	char *outbox[OUTBOX];
	size_t outbox_length[OUTBOX];
	int queued;
	volatile int up, running;
	// Of this connection, on the relay's own thread but for |closed|.
	char subscription[16];
	volatile int closed;              // The relay ended the subscription, so no events come.
	uint64_t ask_ms, asked_ms;        // When to ask again, 0 for not at all, and when it was last asked for.
	uint32_t ask_wait_ms;
} relay;

struct relays {
	relay_handlers handlers;
	plat_mutex *mutex; // The outboxes and the seen ids.
	plat_mutex *event; // One event callback at a time.
	relay relay[RELAY_LIMIT];
	int count;
	volatile int stopping;
	char seen[SEEN][65];
	unsigned seen_next;
};

// Whether this id came before, noting it if not.
static int seen_before(relays *pool, const char *id)
{
	int before = 0;
	plat_lock(pool->mutex);
	for (int i = 0; i < SEEN && !before; i++)
		before = !strcmp(pool->seen[i], id);
	if (!before) {
		strcpy(pool->seen[pool->seen_next % SEEN], id);
		pool->seen_next++;
	}
	plat_unlock(pool->mutex);
	return before;
}

// The relay closed a subscription. Only the pool's own is asked for again here: whoever publishes others repeats them.
static void subscription_closed(relay *r, json message)
{
	// These would be answered the same each time.
	static const char *const final[] = { "blocked:", "restricted:", "auth-required:", "pow:" };
	json value;
	char name[sizeof r->subscription];
	if (json_item(message, 1, &value) || json_string(value, name, sizeof name) < 0 || strcmp(name, r->subscription) ||
		r->closed)
		return;
	r->closed = 1;
	r->ask_ms = 0;
	if (!json_item(message, 2, &value) && json_is_string(value))
		for (size_t i = 0; i < sizeof final / sizeof *final; i++)
			// |at| is at the opening quote.
			if (value.length > strlen(final[i]) && !memcmp(value.at + 1, final[i], strlen(final[i])))
				return;
	const uint64_t now = plat_ms();
	if (!r->ask_wait_ms || now - r->asked_ms >= ASK_STEADY_MS)
		r->ask_wait_ms = ASK_FIRST_MS;
	r->ask_ms = now + r->ask_wait_ms;
	r->ask_wait_ms = r->ask_wait_ms * 2 < ASK_MOST_MS ? r->ask_wait_ms * 2 : ASK_MOST_MS;
}

// Sends the pool's subscription, with |space| to write it in. 0 when it went out.
static int subscribe(relay *r, ws *socket, char *space)
{
	buffer request = { space, 0, MESSAGE_LIMIT, 0 };
	json message, name;
	r->pool->handlers.request(r->pool->handlers.context, &request);
	if (request.overflow || ws_send_text(socket, request.text, request.length))
		return -1;
	if (json_parse(&message, request.text, request.length) || json_item(message, 1, &name) ||
		json_string(name, r->subscription, sizeof r->subscription) < 0)
		r->subscription[0] = 0;
	r->asked_ms = plat_ms();
	r->ask_ms = 0;
	r->closed = 0;
	return 0;
}

static void handle(relay *r, const char *text, size_t length)
{
	relays *pool = r->pool;
	json message, kind, event, id;
	char name[16], id_text[72];
	extern int link_debug;
	if (link_debug)
		plat_log("relay %s: %u bytes: %.70s", r->url, (unsigned)length, text);
	if (json_parse(&message, text, length) || json_item(message, 0, &kind) || json_string(kind, name, sizeof name) < 0)
		return;
	if (!strcmp(name, "EVENT")) {
		if (json_item(message, 2, &event) || json_member(event, "id", &id) ||
			json_string(id, id_text, sizeof id_text) != 64 || seen_before(pool, id_text))
			return;
		plat_lock(pool->event);
		pool->handlers.event(pool->handlers.context, event);
		plat_unlock(pool->event);
	} else if (!strcmp(name, "NOTICE") || !strcmp(name, "CLOSED")) {
		char shown[120];
		const size_t shown_length = length < sizeof shown - 1 ? length : sizeof shown - 1;
		memcpy(shown, text, shown_length);
		shown[shown_length] = 0;
		plat_log("relay %s: %s", r->url, shown);
		if (name[0] == 'C')
			subscription_closed(r, message);
	} else if (!strcmp(name, "OK")) {
		json accepted;
		if (!json_item(message, 2, &accepted) && accepted.length == 5) { // false
			char shown[160];
			const size_t shown_length = length < sizeof shown - 1 ? length : sizeof shown - 1;
			memcpy(shown, text, shown_length);
			shown[shown_length] = 0;
			plat_log("relay %s refused an event: %s", r->url, shown);
		}
	}
}

static void run(void *context)
{
	relay *r = context;
	relays *pool = r->pool;
	char *message = plat_alloc(MESSAGE_LIMIT);
	while (message && !pool->stopping) {
		ws *socket = ws_open(r->url, 10000);
		if (socket) {
			r->ask_wait_ms = 0;
			if (subscribe(r, socket, message)) {
				ws_close(socket);
				socket = NULL;
			}
		}
		if (socket) {
			plat_log("relay %s: connected, %s", r->url, ws_suite(socket));
			r->up = 1;
			uint64_t next_ping = plat_ms() + PING_MS;
			int alive = 1;
			while (alive && !pool->stopping) {
				for (;;) {
					plat_lock(pool->mutex);
					char *out = r->queued ? r->outbox[0] : NULL;
					const size_t out_length = r->outbox_length[0];
					if (out) {
						r->queued--;
						memmove(r->outbox, r->outbox + 1, sizeof r->outbox[0] * (OUTBOX - 1));
						memmove(r->outbox_length, r->outbox_length + 1, sizeof r->outbox_length[0] * (OUTBOX - 1));
					}
					plat_unlock(pool->mutex);
					if (!out)
						break;
					alive = alive && !ws_send_text(socket, out, out_length);
					plat_free(out);
				}
				if (alive && plat_ms() >= next_ping) {
					next_ping = plat_ms() + PING_MS;
					alive = !ws_ping(socket);
				}
				if (alive && r->ask_ms && plat_ms() >= r->ask_ms) {
					plat_log("relay %s: subscribing again", r->url);
					alive = !subscribe(r, socket, message);
				}
				const int got = alive ? ws_receive(socket, message, MESSAGE_LIMIT, 100) : -1;
				if (got < 0)
					alive = 0;
				else if (got > 0)
					handle(r, message, (size_t)got);
			}
			r->up = 0;
			ws_close(socket);
			if (!pool->stopping)
				plat_log("relay %s: connection lost", r->url);
		}
		for (uint32_t waited = 0; waited < RETRY_MS && !pool->stopping; waited += 100)
			plat_sleep(100);
	}
	plat_free(message);
	r->running = 0;
}

relays *relays_start(const char *const *urls, int count, relay_handlers handlers)
{
	relays *pool = plat_alloc(sizeof *pool);
	if (!pool)
		return NULL;
	pool->handlers = handlers;
	pool->mutex = plat_mutex_new();
	pool->event = plat_mutex_new();
	for (int i = 0; i < count && pool->count < RELAY_LIMIT; i++) {
		relay *r = &pool->relay[pool->count];
		if (strlen(urls[i]) >= sizeof r->url)
			continue;
		strcpy(r->url, urls[i]);
		r->pool = pool;
		r->running = 1;
		if (plat_thread_light(run, r))
			r->running = 0;
		else
			pool->count++;
	}
	return pool;
}

void relays_publish(relays *pool, const char *message, size_t length)
{
	for (int i = 0; i < pool->count; i++) {
		relay *r = &pool->relay[i];
		char *copy = plat_alloc(length + 1);
		if (!copy)
			return;
		memcpy(copy, message, length);
		plat_lock(pool->mutex);
		if (r->queued == OUTBOX) { // The oldest goes: signals are only worth sending fresh.
			plat_free(r->outbox[0]);
			memmove(r->outbox, r->outbox + 1, sizeof r->outbox[0] * (OUTBOX - 1));
			memmove(r->outbox_length, r->outbox_length + 1, sizeof r->outbox_length[0] * (OUTBOX - 1));
			r->queued--;
		}
		r->outbox[r->queued] = copy;
		r->outbox_length[r->queued] = length;
		r->queued++;
		plat_unlock(pool->mutex);
	}
}

int relays_up(relays *pool)
{
	int up = 0;
	for (int i = 0; i < pool->count; i++)
		up += pool->relay[i].up && !pool->relay[i].closed;
	return up;
}

void relays_stop(relays *pool)
{
	// Lets queued messages (a bye) leave first.
	for (uint32_t waited = 0; waited < 1500; waited += 50) {
		int queued = 0;
		for (int i = 0; i < pool->count; i++)
			queued += pool->relay[i].up ? pool->relay[i].queued : 0;
		if (!queued)
			break;
		plat_sleep(50);
	}
	pool->stopping = 1;
	for (int i = 0; i < pool->count; i++) {
		while (pool->relay[i].running)
			plat_sleep(20);
		for (int q = 0; q < pool->relay[i].queued; q++)
			plat_free(pool->relay[i].outbox[q]);
	}
	plat_free(pool);
}
