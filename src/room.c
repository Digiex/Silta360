#include "room.h"

#include <string.h>

#include "ice.h"
#include "nostr.h"
#include "plat.h"
#include "relay.h"

enum {
	SIGNAL_KIND = 23360,   // Ephemeral.
	FRESH_SECONDS = 60,    // Relays hand out what they still hold to new subscriptions.
	TICK_MS = 250,
	HELLO_MS = 30000,
	HELLO_REPLY_GAP_MS = 2000,
	SEEN_MS = 75000, // Members announce themselves every HELLO_MS; two missed and one is taken to be gone.
	SEEN = 32,
	CONNECT_TIMEOUT_MS = 30000,
	QUEUE = 32,
	SIGNAL_LIMIT = 6 * 1024, // A signal's JSON; a description is at most about 4 KB.
	PORT_ATTEMPTS = 5,
	NOTE_LIMIT = 13, // One less than an Ethernet header, so no member takes a note for a frame.
	NOTE_TEXT = NOTE_LIMIT - 3,
	NAME_MS = 30000,
	UNREACHABLE_MS = 90000, // An attempt is made at each hello, every 30 s: quiet for this long, it is gone.
};
static const char kind_text[] = "23360";
int link_debug;
static int getenv_debug(void)
{
	return link_debug;
}

typedef struct agent agent;
typedef struct {
	uint64_t id;
	ice *connection;
	agent *context;
	int offering, connected, described;
	uint64_t started_ms;
	char path[24];
	uint64_t next_name_ms;
	int names_sent;
	char name[ROOM_NAME_BYTES];
	uint8_t name_part[4 * NOTE_TEXT], name_length[4];
	int name_change, name_have;
} peer;

// What an ICE connection's handlers get, which outlives the peer entry it was made for.
struct agent {
	room *room;
	uint64_t peer;
	uint64_t session;
};

typedef struct {
	enum { NONE, EVENT, GATHERED, CONNECTED, FAILED } type;
	uint64_t peer, session;
	char *text; // From plat_alloc: an event's JSON or a description.
} task;

struct room {
	room_config config;
	relays *relays;
	nostr_keys keys;
	char tag[65];
	uint8_t key[32];
	uint64_t self;
	char name[ROOM_NAME_BYTES];
	int name_change;
	struct {
		uint64_t id, failed_ms;
	} unreachable[ROOM_PEERS];
	uint16_t port;
	plat_mutex *mutex; // The peers and the queue.
	peer peers[ROOM_PEERS];
	task queue[QUEUE];
	int queued;
	uint64_t next_session;
	uint64_t next_hello_ms, last_hello_reply_ms;
	volatile int stopping, running, listening, heard;
	uint64_t heard_from;
	struct {
		uint64_t id, ms;
	} seen[SEEN]; // Who announced themselves while this side listened; ms 0 for a free entry.
};

static void id_text(char out[17], uint64_t id)
{
	uint8_t bytes[8];
	for (int i = 0; i < 8; i++)
		bytes[i] = (uint8_t)(id >> (56 - 8 * i));
	hex_encode(out, bytes, 8);
}

static int id_parse(const char *text, uint64_t *id)
{
	uint8_t bytes[8];
	if (strlen(text) != 16 || hex_decode(bytes, text, 8))
		return -1;
	*id = 0;
	for (int i = 0; i < 8; i++)
		*id = *id << 8 | bytes[i];
	return 0;
}

static uint16_t random_port(void)
{
	uint8_t bytes[2];
	plat_random(bytes, sizeof bytes);
	return (uint16_t)(49152 + ((bytes[0] << 8 | bytes[1]) % 16384));
}

static void post(room *r, int type, uint64_t peer_id, uint64_t session, const char *text, size_t length)
{
	char *copy = NULL;
	if (text) {
		copy = plat_alloc(length + 1);
		if (!copy)
			return;
		memcpy(copy, text, length);
	}
	plat_lock(r->mutex);
	if (r->queued < QUEUE) {
		r->queue[r->queued++] = (task){ type, peer_id, session, copy };
		copy = NULL;
	}
	plat_unlock(r->mutex);
	plat_free(copy); // Dropped when the queue is full; the peer asks again.
}

// The entry of |id|, with the mutex held. NULL when there is none.
static peer *find(room *r, uint64_t id)
{
	for (int i = 0; i < ROOM_PEERS; i++)
		if (r->peers[i].connection && r->peers[i].id == id)
			return &r->peers[i];
	return NULL;
}

static void publish(room *r, const char *type, int has_to, uint64_t to, const char *description)
{
	char from_text[17], to_text[17];
	char *work = plat_alloc(3 * SIGNAL_LIMIT);
	if (!work)
		return;
	buffer signal = { work, 0, SIGNAL_LIMIT, 0 };
	buffer sealed = { work + SIGNAL_LIMIT, 0, SIGNAL_LIMIT * 2 - 512, 0 };
	id_text(from_text, r->self);
	put(&signal, "{\"t\":\"");
	put(&signal, type);
	put(&signal, "\",\"from\":\"");
	put(&signal, from_text);
	put(&signal, "\"");
	if (has_to) {
		id_text(to_text, to);
		put(&signal, ",\"to\":\"");
		put(&signal, to_text);
		put(&signal, "\"");
	}
	if (description) {
		put(&signal, ",\"sdp\":");
		put_json_string(&signal, description, strlen(description));
	}
	put(&signal, "}");
	if (!signal.overflow && !nostr_seal(&sealed, r->key, (const uint8_t *)signal.text, signal.length, kind_text)) {
		sealed.text[sealed.length] = 0;
		const size_t size = sealed.length + 512;
		buffer message = { plat_alloc(size), 0, size, 0 };
		if (message.text &&
			!nostr_event_message(&message, &r->keys, plat_unix_time(), SIGNAL_KIND, "x", r->tag, sealed.text))
			relays_publish(r->relays, message.text, message.length);
		plat_free(message.text);
	} else {
		plat_log("room: a %s signal didn't fit", type);
	}
	plat_free(work);
}

// A connection with |id| could not be made (|failed|), or it connected or left.
static void reach(room *r, uint64_t id, int failed)
{
	plat_lock(r->mutex);
	int at = -1;
	for (int i = 0; i < ROOM_PEERS; i++)
		if (r->unreachable[i].id == id)
			at = i;
	for (int i = 0; i < ROOM_PEERS && at < 0 && failed; i++)
		if (!r->unreachable[i].id)
			at = i;
	if (at >= 0) {
		r->unreachable[at].id = failed ? id : 0;
		r->unreachable[at].failed_ms = plat_ms();
	}
	plat_unlock(r->mutex);
}

int room_unreachable(room *r, uint64_t *out, int max)
{
	int count = 0;
	const uint64_t now = plat_ms();
	plat_lock(r->mutex);
	for (int i = 0; i < ROOM_PEERS; i++) {
		if (r->unreachable[i].id && now - r->unreachable[i].failed_ms > UNREACHABLE_MS)
			r->unreachable[i].id = 0;
		if (!r->unreachable[i].id)
			continue;
		if (count < max)
			out[count] = r->unreachable[i].id;
		count++;
	}
	plat_unlock(r->mutex);
	return count;
}

static void drop(room *r, uint64_t id, const char *reason)
{
	peer dropped = { 0 };
	plat_lock(r->mutex);
	peer *entry = find(r, id);
	if (entry) {
		dropped = *entry;
		memset(entry, 0, sizeof *entry);
	}
	plat_unlock(r->mutex);
	if (!dropped.connection)
		return;
	ice_stop(dropped.connection);
	plat_free(dropped.context);
	char name[17];
	id_text(name, id);
	plat_log("room: peer %s %s", name, reason);
	if (dropped.connected && r->config.gone)
		r->config.gone(r->config.context, id, reason);
}

static void on_gathered(void *context, const char *description)
{
	agent *a = context;
	// How many addresses of each kind were found; the addresses themselves stay out of the log.
	int host = 0, reflexive = 0, relayed = 0;
	for (const char *at = description; (at = strstr(at, " typ ")) != NULL; at += 5) {
		host += !strncmp(at + 5, "host", 4);
		reflexive += !strncmp(at + 5, "srflx", 5);
		relayed += !strncmp(at + 5, "relay", 5);
	}
	plat_log("room: own addresses gathered: %d host, %d from STUN, %d relayed", host, reflexive, relayed);
	post(a->room, GATHERED, a->peer, a->session, description, strlen(description));
}

static void on_state(void *context, int connected)
{
	agent *a = context;
	post(a->room, connected ? CONNECTED : FAILED, a->peer, a->session, NULL, 0);
}

// A note: 'S', 'n', then the change count (4 bits), the last part's number (2) and this one's (2), then text.
static void note(agent *a, const uint8_t *data, size_t bytes)
{
	if (bytes < 3 || data[0] != 'S' || data[1] != 'n')
		return;
	const int change = data[2] >> 4, last = data[2] >> 2 & 3, part = data[2] & 3;
	const size_t length = bytes - 3;
	if (part > last || (part < last && length != NOTE_TEXT))
		return;
	plat_lock(a->room->mutex);
	peer *entry = find(a->room, a->peer);
	if (entry && entry->context == a) {
		if (entry->name_change != change || !entry->name_have) {
			entry->name_change = change;
			entry->name_have = 0;
		}
		entry->name_have |= 1 << part;
		memcpy(entry->name_part + part * NOTE_TEXT, data + 3, length);
		entry->name_length[part] = (uint8_t)length;
		if (entry->name_have == (2 << last) - 1) {
			// A stranger's text: printable ASCII only. Never logged, as addresses are not.
			char name[ROOM_NAME_BYTES];
			int out = 0;
			const int total = last * NOTE_TEXT + entry->name_length[last];
			for (int i = 0; i < total && out < ROOM_NAME_BYTES - 1; i++)
				if (entry->name_part[i] >= 0x20 && entry->name_part[i] < 0x7F)
					name[out++] = (char)entry->name_part[i];
			name[out] = 0;
			entry->name_have = 0;
			if (strcmp(name, entry->name)) {
				strcpy(entry->name, name);
				plat_log("room: a peer told its name (%d letters)", out);
			}
		}
	}
	plat_unlock(a->room->mutex);
}

// With the mutex held.
static void tell_name(room *r, peer *to)
{
	const int length = (int)strlen(r->name), last = length ? (length - 1) / NOTE_TEXT : 0;
	for (int part = 0; part <= last; part++) {
		uint8_t data[NOTE_LIMIT] = { 'S', 'n', (uint8_t)(r->name_change << 4 | last << 2 | part) };
		const int bytes = part < last ? NOTE_TEXT : length - part * NOTE_TEXT;
		memcpy(data + 3, r->name + part * NOTE_TEXT, (size_t)bytes);
		ice_send(to->connection, data, 3 + (size_t)bytes);
	}
}

void room_set_name(room *r, const char *name)
{
	plat_lock(r->mutex);
	if (strncmp(r->name, name, ROOM_NAME_BYTES - 1)) {
		strncpy(r->name, name, ROOM_NAME_BYTES - 1);
		r->name[ROOM_NAME_BYTES - 1] = 0;
		r->name_change = r->name_change % 15 + 1; // 1 to 15: 0 means no name was ever set, and nothing is sent
		for (int i = 0; i < ROOM_PEERS; i++)
			r->peers[i].next_name_ms = r->peers[i].names_sent = 0;
	}
	plat_unlock(r->mutex);
}

static void on_data(void *context, const uint8_t *data, size_t bytes)
{
	agent *a = context;
	if (bytes < 14) {
		note(a, data, bytes);
		return;
	}
	a->room->config.frame(a->room->config.context, a->peer, data, bytes);
}

static void start(room *r, uint64_t id, int offering, const char *offer)
{
	char name[17];
	id_text(name, id);
	for (int attempt = 0; attempt < PORT_ATTEMPTS; attempt++) {
		agent *context = plat_alloc(sizeof *context);
		if (!context)
			return;
		*context = (agent){ r, id, ++r->next_session };
		// The entry goes in first: the handlers may run before ice_start returns.
		plat_lock(r->mutex);
		peer *entry = NULL;
		for (int i = 0; i < ROOM_PEERS && !entry; i++)
			if (!r->peers[i].connection && !r->peers[i].context)
				entry = &r->peers[i];
		if (entry)
			*entry = (peer){ .id = id, .context = context, .offering = offering, .described = !offering, .started_ms = plat_ms() };
		plat_unlock(r->mutex);
		if (!entry) {
			plat_free(context);
			plat_log("room: no room for peer %s", name);
			return;
		}
		ice *connection = ice_start(r->port, r->config.stun_host, r->config.stun_port, offer,
			(ice_handlers){ on_gathered, on_state, on_data }, context);
		plat_lock(r->mutex);
		if (connection)
			entry->connection = connection;
		else
			memset(entry, 0, sizeof *entry);
		plat_unlock(r->mutex);
		if (connection)
			return;
		plat_free(context);
		if (!offering && attempt == 0) {
			// Either the offer doesn't parse or the port is taken; one more port tells which.
		}
		const uint16_t taken = r->port;
		r->port = random_port();
		plat_log("room: no ICE on UDP port %u for peer %s, the room moves to %u", taken, name, r->port);
	}
}

static void hello(room *r, uint64_t from)
{
	plat_lock(r->mutex);
	const int known = find(r, from) != NULL;
	plat_unlock(r->mutex);
	if (known)
		return;
	if (r->self > from) {
		start(r, from, 1, NULL);
		return;
	}
	const uint64_t now = plat_ms();
	if (now - r->last_hello_reply_ms >= HELLO_REPLY_GAP_MS) {
		r->last_hello_reply_ms = now;
		publish(r, "hello", 0, 0, NULL);
	} else if (r->next_hello_ms > r->last_hello_reply_ms + HELLO_REPLY_GAP_MS) {
		// A reply too soon after the last one is owed, not dropped: a member that began to listen after that one
		// would otherwise wait for the next regular hello. Same thread as the loop that sends it.
		r->next_hello_ms = r->last_hello_reply_ms + HELLO_REPLY_GAP_MS;
	}
}

static void offer(room *r, uint64_t from, const char *description)
{
	int restart = 0;
	plat_lock(r->mutex);
	peer *entry = find(r, from);
	// Both offered at once: the larger id's offer stands.
	const int ours_stands = entry && entry->offering && r->self > from;
	restart = entry && !ours_stands;
	plat_unlock(r->mutex);
	if (ours_stands)
		return;
	if (restart)
		drop(r, from, "started over");
	start(r, from, 0, description);
}

static void answer(room *r, uint64_t from, const char *description)
{
	plat_lock(r->mutex);
	peer *entry = find(r, from);
	ice *connection = entry && entry->offering ? entry->connection : NULL;
	if (connection)
		entry->described = 1;
	plat_unlock(r->mutex);
	if (connection && ice_answer(connection, description))
		drop(r, from, "sent an answer that doesn't parse");
}

// On the room's thread; room_members_seen reads without the lock, and a count that is off by one for a moment
// does no harm.
static void note_seen(room *r, uint64_t id, int present)
{
	const uint64_t now = plat_ms();
	int at = -1;
	for (int i = 0; i < SEEN; i++) {
		if (r->seen[i].ms && r->seen[i].id == id)
			at = i;
		else if (at < 0 && (!r->seen[i].ms || now - r->seen[i].ms > SEEN_MS))
			at = i;
	}
	for (int i = 0; i < SEEN; i++)
		if (r->seen[i].ms && r->seen[i].id == id && i != at)
			r->seen[i].ms = 0;
	if (at < 0)
		return;
	r->seen[at].id = id;
	r->seen[at].ms = present ? (now ? now : 1) : 0;
}

static void received(room *r, const char *event_text)
{
	json event, created, content, member;
	int64_t created_at;
	const int64_t now = plat_unix_time();
	if (json_parse(&event, event_text, strlen(event_text)) || json_member(event, "created_at", &created) ||
		json_integer(created, &created_at) || created_at < now - FRESH_SECONDS || created_at > now + FRESH_SECONDS ||
		json_member(event, "content", &content) || !json_is_string(content))
		return;
	char *work = plat_alloc(2 * SIGNAL_LIMIT);
	if (!work)
		return;
	char *plain = work, *description = work + SIGNAL_LIMIT;
	if (getenv_debug())
		plat_log("room: event, content %u characters", (unsigned)content.length);
	// Base64 holds nothing to unescape.
	const int plain_bytes = nostr_open((uint8_t *)plain, SIGNAL_LIMIT, r->key, content.at + 1, content.length - 2,
		kind_text);
	if (getenv_debug())
		plat_log("room: opened to %d bytes: %.60s", plain_bytes, plain_bytes > 0 ? plain : "");
	json signal;
	char type[12], from_text[20], to_text[20];
	uint64_t from, to;
	if (plain_bytes > 0 && !json_parse(&signal, plain, (size_t)plain_bytes) && !json_member(signal, "t", &member) &&
		json_string(member, type, sizeof type) > 0 && !json_member(signal, "from", &member) &&
		json_string(member, from_text, sizeof from_text) > 0 && !id_parse(from_text, &from) && from != r->self) {
		const int has_to = !json_member(signal, "to", &member);
		const int to_us = !has_to ||
			(json_string(member, to_text, sizeof to_text) > 0 && !id_parse(to_text, &to) && to == r->self);
		description[0] = 0;
		const int has_description = !json_member(signal, "sdp", &member);
		if (r->listening) {
			// Someone who has left since is nobody to join for.
			if (!strcmp(type, "hello")) {
				note_seen(r, from, 1);
				r->heard_from = from;
				r->heard = 1;
				char name[17];
				id_text(name, from);
				plat_log("room: heard %s", name);
			} else if (!strcmp(type, "bye")) {
				note_seen(r, from, 0);
				if (from == r->heard_from)
					r->heard = 0;
			}
		} else if (to_us && (!has_description || json_string(member, description, SIGNAL_LIMIT) >= 0)) {
			if (!strcmp(type, "hello"))
				hello(r, from);
			else if (!strcmp(type, "offer"))
				offer(r, from, description);
			else if (!strcmp(type, "answer"))
				answer(r, from, description);
			else if (!strcmp(type, "bye")) {
				reach(r, from, 0);
				drop(r, from, "left");
			}
		}
	}
	plat_free(work);
}

static void run_task(room *r, task t)
{
	if (t.type == EVENT) {
		received(r, t.text);
		return;
	}
	plat_lock(r->mutex);
	peer *entry = find(r, t.peer);
	const int current = entry && entry->context->session == t.session;
	const int offering = current && entry->offering;
	const int was_connected = current && entry->connected;
	ice *connection = current ? entry->connection : NULL;
	if (current && t.type == CONNECTED)
		entry->connected = 1;
	plat_unlock(r->mutex);
	if (!current)
		return;
	if (t.type == GATHERED) {
		publish(r, offering ? "offer" : "answer", 1, t.peer, t.text);
	} else if (t.type == FAILED) {
		if (!was_connected)
			reach(r, t.peer, 1);
		drop(r, t.peer, was_connected ? "lost the connection" : "couldn't connect");
	} else if (t.type == CONNECTED && !was_connected) {
		char name[17], path[48];
		id_text(name, t.peer);
		ice_path(connection, path, sizeof path);
		plat_lock(r->mutex);
		entry = find(r, t.peer);
		if (entry && entry->context->session == t.session) {
			strncpy(entry->path, path, sizeof entry->path - 1);
			entry->path[sizeof entry->path - 1] = 0;
		}
		plat_unlock(r->mutex);
		reach(r, t.peer, 0);
		plat_log("room: connected to peer %s, %s", name, path);
		if (r->config.connected)
			r->config.connected(r->config.context, t.peer, path);
	}
}

static void run(void *context)
{
	room *r = context;
	while (!r->stopping) {
		for (;;) {
			plat_lock(r->mutex);
			task t = { NONE, 0, 0, NULL };
			if (r->queued) {
				t = r->queue[0];
				r->queued--;
				memmove(r->queue, r->queue + 1, sizeof r->queue[0] * (QUEUE - 1));
			}
			plat_unlock(r->mutex);
			if (t.type == NONE)
				break;
			run_task(r, t);
			plat_free(t.text);
		}
		const uint64_t now = plat_ms();
		if (!r->listening && now >= r->next_hello_ms) {
			publish(r, "hello", 0, 0, NULL);
			r->next_hello_ms = now + HELLO_MS;
		}
		uint64_t stalled[ROOM_PEERS];
		int stalled_count = 0;
		plat_lock(r->mutex);
		for (int i = 0; i < ROOM_PEERS; i++)
			if (r->peers[i].connection && !r->peers[i].connected && now - r->peers[i].started_ms > CONNECT_TIMEOUT_MS)
				stalled[stalled_count++] = r->peers[i].id;
		for (int i = 0; i < ROOM_PEERS; i++) {
			peer *p = &r->peers[i];
			if (p->connection && p->connected && r->name_change && now >= p->next_name_ms) {
				tell_name(r, p);
				p->next_name_ms = now + (p->names_sent < 3 ? 1000 : NAME_MS);
				p->names_sent++;
			}
		}
		plat_unlock(r->mutex);
		for (int i = 0; i < stalled_count; i++) {
			reach(r, stalled[i], 1);
			drop(r, stalled[i], "didn't connect in time");
		}
		plat_sleep(TICK_MS);
	}
	r->running = 0;
}

static void relay_request(void *context, buffer *out)
{
	room *r = context;
	nostr_request_message(out, "room", SIGNAL_KIND, 'x', r->tag, plat_unix_time() - FRESH_SECONDS);
}

static void relay_event(void *context, json event)
{
	post(context, EVENT, 0, 0, event.at, event.length);
}

room *room_join(const room_config *config)
{
	room *r = plat_alloc(sizeof *r);
	if (!r)
		return NULL;
	uint8_t tag[32];
	r->config = *config;
	r->listening = config->listen != 0;
	r->mutex = plat_mutex_new();
	nostr_derive(tag, config->secret, config->secret_bytes, "xenia room tag");
	hex_encode(r->tag, tag, sizeof tag);
	nostr_derive(r->key, config->secret, config->secret_bytes, "xenia room key");
	r->self = config->self;
	while (!r->self)
		plat_random(&r->self, sizeof r->self);
	r->port = random_port();
	if (!r->mutex || nostr_keys_generate(&r->keys)) {
		plat_free(r);
		return NULL;
	}
	r->relays = relays_start(config->relays, config->relay_count, (relay_handlers){ relay_request, relay_event, r });
	r->running = 1;
	if (!r->relays || plat_thread(run, r)) {
		r->running = 0;
		plat_log("room: can't start");
	}
	char name[17];
	id_text(name, r->self);
	plat_log("room: %s as %s, UDP port %u", r->listening ? "listening" : "joined", name, r->port);
	return r;
}

int room_send(room *r, uint64_t id, const uint8_t *data, size_t bytes)
{
	plat_lock(r->mutex);
	peer *entry = find(r, id);
	const int result = entry && entry->connected ? ice_send(entry->connection, data, bytes) : -1;
	plat_unlock(r->mutex);
	return result;
}

void room_send_all(room *r, const uint8_t *data, size_t bytes)
{
	plat_lock(r->mutex);
	for (int i = 0; i < ROOM_PEERS; i++)
		if (r->peers[i].connection && r->peers[i].connected)
			ice_send(r->peers[i].connection, data, bytes);
	plat_unlock(r->mutex);
}

int room_connected(room *r)
{
	int count = 0;
	plat_lock(r->mutex);
	for (int i = 0; i < ROOM_PEERS; i++)
		count += r->peers[i].connection && r->peers[i].connected;
	plat_unlock(r->mutex);
	return count;
}

int room_peers(room *r, room_peer *out, int max)
{
	int count = 0;
	plat_lock(r->mutex);
	for (int i = 0; i < ROOM_PEERS; i++) {
		if (!r->peers[i].connection)
			continue;
		if (count < max) {
			out[count].id = r->peers[i].id;
			out[count].connected = r->peers[i].connected;
			memcpy(out[count].path, r->peers[i].path, sizeof out[count].path);
			memcpy(out[count].name, r->peers[i].name, sizeof out[count].name);
		}
		count++;
	}
	plat_unlock(r->mutex);
	return count;
}

int room_members_seen(room *r)
{
	const uint64_t now = plat_ms();
	int count = 0;
	for (int i = 0; i < SEEN; i++)
		count += r->seen[i].ms && now - r->seen[i].ms <= SEEN_MS;
	return count;
}

int room_heard(room *r)
{
	const int heard = r->heard;
	r->heard = 0;
	return heard;
}

void room_activate(room *r)
{
	r->next_hello_ms = 0;
	r->listening = 0;
}

int room_relays_up(room *r)
{
	return relays_up(r->relays);
}

void room_leave(room *r)
{
	r->stopping = 1;
	while (r->running)
		plat_sleep(20);
	if (!r->listening)
		publish(r, "bye", 0, 0, NULL);
	relays_stop(r->relays);
	for (int i = 0; i < ROOM_PEERS; i++) {
		if (r->peers[i].connection)
			ice_stop(r->peers[i].connection);
		plat_free(r->peers[i].context);
	}
	for (int i = 0; i < r->queued; i++)
		plat_free(r->queue[i].text);
	plat_free(r);
}

void room_publish(room *r, const char *message, size_t length)
{
	relays_publish(r->relays, message, length);
}

void room_reader_make(room_reader *out, const uint8_t *secret, size_t secret_bytes)
{
	uint8_t tag[32];
	nostr_derive(tag, secret, secret_bytes, "xenia room tag");
	hex_encode(out->tag, tag, sizeof tag);
	nostr_derive(out->key, secret, secret_bytes, "xenia room key");
}

int room_reader_announcement(const room_reader *reader, const char *content, size_t content_length,
	int64_t created_at, uint64_t *from)
{
	enum { PLAIN = 200 }; // An announcement is short; an offer or an answer is not, and does not open into this.
	const int64_t now = plat_unix_time();
	char plain[PLAIN], type[12], from_text[20];
	json signal, member;
	if (created_at < now - FRESH_SECONDS || created_at > now + FRESH_SECONDS)
		return -1;
	const int bytes = nostr_open((uint8_t *)plain, sizeof plain, reader->key, content, content_length, kind_text);
	if (bytes <= 0 || json_parse(&signal, plain, (size_t)bytes) || json_member(signal, "t", &member) ||
		json_string(member, type, sizeof type) <= 0 || json_member(signal, "from", &member) ||
		json_string(member, from_text, sizeof from_text) <= 0 || id_parse(from_text, from))
		return -1;
	return !strcmp(type, "hello") ? 1 : !strcmp(type, "bye") ? 0 : -1;
}
