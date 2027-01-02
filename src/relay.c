#include "relay.h"

#include <string.h>

#include "plat.h"
#include "ws.h"

enum { OUTBOX = 8, MESSAGE_LIMIT = 16 * 1024, SEEN = 64, PING_MS = 30000, RETRY_MS = 5000,
	ASK_FIRST_MS = 2000, ASK_MOST_MS = 300000, // Before asking again for a subscription the relay closed, doubled each time.
	TRIES = 2,            // Failures in a row before a spare is used. One is enough for a relay that failed before.
	REST_MOST_MS = 3600000,
};

const char *const relay_defaults[RELAY_DEFAULTS] = {
	"wss://nos.lol", "wss://relay.nostr.net", "wss://relay.snort.social", "wss://relay.ditto.pub", "wss://nostr.mom",
};
uint32_t relay_rest_ms = 300000, relay_steady_ms = 60000;

// One of the list. Under the pool's mutex.
typedef struct {
	char url[160];
	uint64_t rest_until_ms;
	uint32_t rest_ms; // How long it rests the next time, 0 while it is not known to fail.
	int failures;
} address;

typedef struct {
	relays *pool;
	int at;          // Which of the list, changed under the pool's mutex.
	const char *url; // Its address.
	int give_up;     // The relay won't serve: a spare may.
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
	address list[RELAY_LIST];
	int listed; // More than |count| when there are spares.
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

static int taken(const relays *pool, const relay *by, int at)
{
	for (int i = 0; i < pool->count; i++)
		if (&pool->relay[i] != by && pool->relay[i].at == at)
			return 1;
	return 0;
}

// The first of the list that is free and not resting, or else the free one whose rest ends first.
static void choose(relay *r)
{
	relays *pool = r->pool;
	if (pool->listed <= pool->count)
		return;
	const uint64_t now = plat_ms();
	int best = -1;
	plat_lock(pool->mutex);
	for (int i = 0; i < pool->listed; i++) {
		if (taken(pool, r, i))
			continue;
		if (now >= pool->list[i].rest_until_ms) {
			best = i;
			break;
		}
		if (best < 0 || pool->list[i].rest_until_ms < pool->list[best].rest_until_ms)
			best = i;
	}
	const int changed = best >= 0 && best != r->at;
	if (changed) {
		r->at = best;
		r->url = pool->list[best].url;
	}
	plat_unlock(pool->mutex);
	if (changed)
		plat_log("relay %s: in use, number %d of the list", r->url, best + 1);
}

// Notes how a connection, or the attempt at one, went.
static void rate(relay *r, int good)
{
	relays *pool = r->pool;
	plat_lock(pool->mutex);
	address *a = &pool->list[r->at];
	if (good) {
		a->failures = 0;
		a->rest_ms = 0;
	} else if (++a->failures >= TRIES || a->rest_ms || r->give_up) {
		a->failures = 0;
		if (!a->rest_ms)
			a->rest_ms = relay_rest_ms;
		a->rest_until_ms = plat_ms() + a->rest_ms;
		a->rest_ms = a->rest_ms * 2 < REST_MOST_MS ? a->rest_ms * 2 : REST_MOST_MS;
	}
	plat_unlock(pool->mutex);
}

// Connected. If nothing was, the network was out and what failed meanwhile says nothing about the relays.
static void came_up(relay *r)
{
	relays *pool = r->pool;
	plat_lock(pool->mutex);
	if (!relays_up(pool))
		for (int i = 0; i < pool->listed; i++) {
			pool->list[i].rest_until_ms = 0;
			pool->list[i].failures = 0;
		}
	r->up = 1;
	plat_unlock(pool->mutex);
}

// Whether to leave this relay for one earlier in the list, so that everyone ends up at the same ones. Only the
// connection furthest down the list does, and only while the others work.
static int better_free(relay *r)
{
	relays *pool = r->pool;
	if (pool->listed <= pool->count)
		return 0;
	const uint64_t now = plat_ms();
	int better = 0;
	plat_lock(pool->mutex);
	for (int i = 0; i < r->at && !better; i++)
		better = !taken(pool, r, i) && now >= pool->list[i].rest_until_ms;
	for (int i = 0; i < pool->count && better; i++) {
		const relay *other = &pool->relay[i];
		better = other == r || (other->at < r->at && other->up && !other->closed);
	}
	plat_unlock(pool->mutex);
	return better;
}

// Whether a relay's reason is one it would give each time.
static int final(json reason)
{
	static const char *const starts[] = { "blocked:", "restricted:", "auth-required:", "pow:" };
	if (json_is_string(reason))
		for (size_t i = 0; i < sizeof starts / sizeof *starts; i++)
			// |at| is at the opening quote.
			if (reason.length > strlen(starts[i]) && !memcmp(reason.at + 1, starts[i], strlen(starts[i])))
				return 1;
	return 0;
}

// The relay closed a subscription. Only the pool's own is asked for again here: whoever publishes others repeats them.
static void subscription_closed(relay *r, json message)
{
	json value;
	char name[sizeof r->subscription];
	if (json_item(message, 1, &value) || json_string(value, name, sizeof name) < 0 || strcmp(name, r->subscription) ||
		r->closed)
		return;
	r->closed = 1;
	r->ask_ms = 0;
	if (!json_item(message, 2, &value) && final(value)) {
		r->give_up = 1;
		return;
	}
	const uint64_t now = plat_ms();
	if (!r->ask_wait_ms || now - r->asked_ms >= relay_steady_ms)
		r->ask_wait_ms = ASK_FIRST_MS;
	r->give_up = r->ask_wait_ms >= ASK_FIRST_MS << (TRIES - 1);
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
		json accepted, reason;
		if (!json_item(message, 2, &accepted) && accepted.length == 5) { // false
			char shown[160];
			const size_t shown_length = length < sizeof shown - 1 ? length : sizeof shown - 1;
			memcpy(shown, text, shown_length);
			shown[shown_length] = 0;
			plat_log("relay %s refused an event: %s", r->url, shown);
			if (!json_item(message, 3, &reason) && final(reason))
				r->give_up = 1;
		}
	}
}

static void run(void *context)
{
	relay *r = context;
	relays *pool = r->pool;
	char *message = plat_alloc(MESSAGE_LIMIT);
	const int spares = pool->listed > pool->count;
	while (message && !pool->stopping) {
		choose(r);
		r->give_up = 0;
		int moving = 0;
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
			came_up(r);
			const uint64_t up_ms = plat_ms();
			int good = 0;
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
				if (!good && !r->closed && plat_ms() - up_ms >= relay_steady_ms) {
					good = 1;
					rate(r, 1);
				}
				if (spares && alive && r->give_up) {
					plat_log("relay %s: does not serve, a spare takes its place", r->url);
					break;
				}
				if (alive && better_free(r)) {
					moving = 1;
					break;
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
				plat_log(moving ? "relay %s: left for one earlier in the list" : "relay %s: connection lost", r->url);
			if (moving)
				continue;
			if (!good || r->give_up)
				rate(r, 0);
		} else
			rate(r, 0);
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
	for (int i = 0; i < count && pool->listed < RELAY_LIST; i++)
		if (strlen(urls[i]) < sizeof pool->list[0].url)
			strcpy(pool->list[pool->listed++].url, urls[i]);
	const int active = pool->listed > RELAY_LIMIT ? RELAY_ACTIVE : pool->listed;
	for (int i = 0; i < active; i++) {
		pool->relay[i].at = i;
		pool->relay[i].url = pool->list[i].url;
	}
	// Known before the first thread looks for spares.
	pool->count = active;
	for (int i = 0; i < active; i++) {
		relay *r = &pool->relay[i];
		r->pool = pool;
		r->running = 1;
		if (plat_thread_light(run, r))
			r->running = 0;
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
