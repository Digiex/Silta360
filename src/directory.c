#include "directory.h"

#include <string.h>

#include "plat.h"
#include "relay.h"
#include "room.h"

static void put_hex32(char out[9], uint32_t value)
{
	static const char HEX[] = "0123456789ABCDEF";
	for (int i = 0; i < 8; i++)
		out[i] = HEX[(value >> (28 - 4 * i)) & 15];
	out[8] = 0;
}

// A stranger's text made safe to show and to send: whole, well-formed UTF-8 characters only, none of them a
// control character. A relay ends the connection of whoever sends it text that is not UTF-8.
static void clean(char *out, size_t size, const char *text)
{
	const unsigned char *at = (const unsigned char *)text;
	size_t length = 0;
	while (*at) {
		const unsigned char lead = *at;
		const size_t bytes = lead < 0x80 ? 1 : lead >= 0xC2 && lead <= 0xDF ? 2 : lead >= 0xE0 && lead <= 0xEF ? 3
			: lead >= 0xF0 && lead <= 0xF4 ? 4 : 0;
		int good = bytes != 0 && !(lead < 0x20 || lead == 0x7F);
		for (size_t i = 1; good && i < bytes; i++)
			good = (at[i] & 0xC0) == 0x80;
		// Not the forms that say a character in more bytes than it needs, a surrogate, or one past the last.
		if (good && bytes == 3)
			good = !(lead == 0xE0 && at[1] < 0xA0) && !(lead == 0xED && at[1] >= 0xA0);
		if (good && bytes == 4)
			good = !(lead == 0xF0 && at[1] < 0x90) && !(lead == 0xF4 && at[1] >= 0x90);
		if (!good) {
			at++;
			continue;
		}
		if (length + bytes > size - 1)
			break;
		memcpy(out + length, at, bytes);
		length += bytes;
		at += bytes;
	}
	out[length] = 0;
}

// Letters only, and none that reads as a digit: a code can be said aloud, and is never one of the numbers the
// shared lobbies have.
static const char CODE_LETTERS[] = "ABCDEFGHJKLMNPQRSTUVWXYZ";

int directory_code_valid(const char *text)
{
	for (int i = 0; i < DIRECTORY_CODE_CHARS; i++)
		if (!text[i] || !strchr(CODE_LETTERS, text[i]))
			return 0;
	return !text[DIRECTORY_CODE_CHARS];
}

void directory_code_make(char out[DIRECTORY_CODE_BYTES])
{
	uint8_t random[DIRECTORY_CODE_CHARS];
	plat_random(random, sizeof random);
	for (int i = 0; i < DIRECTORY_CODE_CHARS; i++)
		out[i] = CODE_LETTERS[random[i] % (sizeof CODE_LETTERS - 1)];
	out[DIRECTORY_CODE_CHARS] = 0;
}

int directory_entry(buffer *out, const nostr_keys *keys, int64_t now, uint32_t title, const char *name,
	uint32_t lobby, const char *code, const char *label, uint32_t players, int hosting)
{
	char id[9], shown[DIRECTORY_NAME_BYTES], lobby_text[12], players_text[12], expiry[24], text[260];
	char own[DIRECTORY_LABEL_BYTES];
	const int coded = code && directory_code_valid(code);
	put_hex32(id, title);
	clean(shown, sizeof shown, name ? name : "");
	clean(own, sizeof own, coded && label ? label : "");
	buffer number = { lobby_text, 0, sizeof lobby_text, 0 };
	put_number(&number, lobby);
	lobby_text[number.length] = 0;
	number = (buffer){ players_text, 0, sizeof players_text, 0 };
	put_number(&number, players);
	players_text[number.length] = 0;
	number = (buffer){ expiry, 0, sizeof expiry, 0 };
	put_number(&number, now + DIRECTORY_KEPT_SECONDS);
	expiry[number.length] = 0;

	// For people: the same words as the text and as the description clients show for a kind they don't know.
	buffer sentence = { text, 0, sizeof text - 1, 0 };
	put(&sentence, hosting ? "Hosting " : "Stopped hosting ");
	put(&sentence, shown[0] ? shown : "title ");
	if (!shown[0])
		put(&sentence, id);
	put(&sentence, " on Xbox 360 System Link");
	if (hosting) {
		put(&sentence, ", ");
		put(&sentence, players_text);
		put(&sentence, players == 1 ? " player" : " players");
		put(&sentence, ". Join with Silta360: lobby ");
		put(&sentence, id);
		if (coded) {
			put(&sentence, " ");
			put(&sentence, code);
			if (own[0]) {
				put(&sentence, " (");
				put(&sentence, own);
				put(&sentence, ")");
			}
		} else if (lobby > 1) {
			put(&sentence, " ");
			put(&sentence, lobby_text);
		}
	}
	put(&sentence, ".");
	text[sentence.length] = 0;

	nostr_tag tags[9] = {
		{ "d", id },
		{ "title", shown },
		{ "lobby", lobby_text },
		{ "players", players_text },
		{ "status", hosting ? "hosting" : "ended" },
		{ "expiration", expiry },
		{ "alt", text },
	};
	int count = 7;
	if (coded) {
		tags[count++] = (nostr_tag){ "code", code };
		tags[count++] = (nostr_tag){ "name", own };
	}
	return nostr_event_tags(out, keys, now, DIRECTORY_KIND, tags, count, text);
}

// --- Reading ---

enum { RECORDS = 64 };

int directory_lists_tests;

// One host's latest entry for one title.
typedef struct {
	char publisher[17]; // The start of its key: enough to tell hosts apart.
	uint32_t title, lobby, players;
	int hosting;
	int64_t at;
	char name[DIRECTORY_NAME_BYTES];
	char code[DIRECTORY_CODE_BYTES];
	char label[DIRECTORY_LABEL_BYTES];
} record;

// A lobby whose announcements are being read, to count who is in it.
enum { WATCH_MEMBERS = 24, WATCH_SETTLE_MS = 6000, WATCH_ASK_MS = 45000, WATCH_SEEN_MS = 75000 };
typedef struct {
	uint32_t title, lobby; // title 0: unused
	char code[DIRECTORY_CODE_BYTES];
	room_reader reader;
	uint64_t since_ms;
	struct {
		uint64_t id, ms;
	} member[WATCH_MEMBERS];
} watch;

struct directory {
	relays *relays;
	plat_mutex *mutex;
	record record[RECORDS];
	int count;
	watch watch[DIRECTORY_COUNTED];
	uint64_t asked_ms;
};

void directory_lobby_name(uint32_t title, uint32_t lobby, const char *code, char *out)
{
	static const char PREFIX[] = "Silta360 lobby ";
	memcpy(out, PREFIX, sizeof PREFIX - 1);
	put_hex32(out + sizeof PREFIX - 1, title);
	if (code && directory_code_valid(code)) {
		char *end = out + strlen(out);
		*end++ = ' ';
		strcpy(end, code);
	} else if (lobby > 1 && lobby <= 9) {
		char *end = out + strlen(out);
		end[0] = ' ';
		end[1] = (char)('0' + lobby);
		end[2] = 0;
	}
}

// An announcement or a bye from one of the watched lobbies.
static void lobby_event(directory *d, json event, int64_t at)
{
	json tags, tag, item, content;
	char name[8], value[72];
	if (json_member(event, "tags", &tags) || json_member(event, "content", &content) || !json_is_string(content))
		return;
	plat_lock(d->mutex);
	for (size_t i = 0; i < 4 && !json_item(tags, i, &tag); i++) {
		if (json_item(tag, 0, &item) || json_string(item, name, sizeof name) != 1 || name[0] != 'x' ||
			json_item(tag, 1, &item) || json_string(item, value, sizeof value) != 64)
			continue;
		for (int w = 0; w < DIRECTORY_COUNTED; w++) {
			watch *lobby = &d->watch[w];
			uint64_t from = 0;
			if (!lobby->title || strcmp(lobby->reader.tag, value))
				continue;
			// Base64 holds nothing to unescape.
			const int said = room_reader_announcement(&lobby->reader, content.at + 1, content.length - 2, at, &from);
			if (said < 0)
				continue;
			const uint64_t now = plat_ms();
			int slot = -1;
			for (int m = 0; m < WATCH_MEMBERS; m++) {
				if (lobby->member[m].ms && lobby->member[m].id == from) {
					slot = m;
					break;
				}
				if (slot < 0 && (!lobby->member[m].ms || now - lobby->member[m].ms > WATCH_SEEN_MS))
					slot = m;
			}
			if (slot >= 0) {
				lobby->member[slot].id = from;
				lobby->member[slot].ms = said ? (now ? now : 1) : 0;
			}
		}
	}
	plat_unlock(d->mutex);
}

// Which lobbies are watched follows the list: its first titles. Called with the list just made.
static void watch_update(directory *d, const directory_game *games, int count)
{
	const uint64_t now = plat_ms();
	int changed = 0;
	plat_lock(d->mutex);
	for (int w = 0; w < DIRECTORY_COUNTED; w++) {
		const uint32_t title = w < count ? games[w].title : 0, lobby = w < count ? games[w].lobby : 0;
		const char *const code = w < count ? games[w].code : "";
		// A title that moved in the list keeps what was heard in its lobby.
		int from = -1;
		for (int o = 0; o < DIRECTORY_COUNTED && from < 0; o++)
			if (title && d->watch[o].title == title && d->watch[o].lobby == lobby && !strcmp(d->watch[o].code, code))
				from = o;
		if (from == w)
			continue;
		changed = 1;
		if (from >= 0) {
			const watch swap = d->watch[w];
			d->watch[w] = d->watch[from];
			d->watch[from] = swap;
			continue;
		}
		memset(&d->watch[w], 0, sizeof d->watch[w]);
		if (title) {
			char name[40];
			directory_lobby_name(title, lobby, code, name);
			room_reader_make(&d->watch[w].reader, (const uint8_t *)name, strlen(name));
			strcpy(d->watch[w].code, code);
			d->watch[w].title = title;
			d->watch[w].lobby = lobby;
			d->watch[w].since_ms = now ? now : 1;
		}
	}
	// Asked again now and then: a relay that reconnected has forgotten the request.
	char text[420];
	buffer message = { text, 0, sizeof text, 0 };
	int lobbies = 0;
	if (changed || now - d->asked_ms >= WATCH_ASK_MS) {
		put(&message, "[\"REQ\",\"lobbies\",{\"kinds\":[");
		put_number(&message, ROOM_SIGNAL_KIND);
		put(&message, "],\"#x\":[");
		for (int w = 0; w < DIRECTORY_COUNTED; w++)
			if (d->watch[w].title) {
				put(&message, lobbies++ ? ",\"" : "\"");
				put(&message, d->watch[w].reader.tag);
				put(&message, "\"");
			}
		put(&message, "],\"since\":");
		put_number(&message, plat_unix_time() - ROOM_FRESH_SECONDS);
		put(&message, "}]");
		d->asked_ms = now;
	}
	plat_unlock(d->mutex);
	if (lobbies && !message.overflow)
		relays_publish(d->relays, message.text, message.length);
}

// How many announced themselves in a watched lobby lately; -1 when the lobby is not watched, or not for long
// enough to have heard everyone.
static int watch_count(directory *d, uint32_t title, uint32_t lobby, const char *code)
{
	const uint64_t now = plat_ms();
	for (int w = 0; w < DIRECTORY_COUNTED; w++) {
		const watch *at = &d->watch[w];
		if (at->title != title || at->lobby != lobby || strcmp(at->code, code))
			continue;
		if (now - at->since_ms < WATCH_SETTLE_MS)
			return -1;
		int count = 0;
		for (int m = 0; m < WATCH_MEMBERS; m++)
			count += at->member[m].ms && now - at->member[m].ms <= WATCH_SEEN_MS;
		return count;
	}
	return -1;
}

static void request(void *context, buffer *out)
{
	(void)context;
	put(out, "[\"REQ\",\"games\",{\"kinds\":[");
	put_number(out, DIRECTORY_KIND);
	put(out, "],\"since\":");
	put_number(out, plat_unix_time() - DIRECTORY_KEPT_SECONDS);
	put(out, ",\"limit\":200}]");
}

static int parse_hex32(const char *text, uint32_t *out)
{
	uint32_t value = 0;
	if (strlen(text) != 8)
		return -1;
	for (int i = 0; i < 8; i++) {
		const char c = text[i];
		const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10
			: c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
		if (digit < 0)
			return -1;
		value = value << 4 | (uint32_t)digit;
	}
	*out = value;
	return 0;
}

static uint32_t parse_count(const char *text)
{
	uint32_t value = 0;
	for (int i = 0; text[i] >= '0' && text[i] <= '9' && i < 4; i++)
		value = value * 10 + (uint32_t)(text[i] - '0');
	return value;
}

// Entries are anyone's to publish: every field is taken as a claim, bounded, and nothing is done because of one.
static void event(void *context, json event)
{
	directory *d = context;
	json member, tags, tag, item;
	int64_t kind = 0, at = 0;
	char publisher[72], name[16], value[220];
	if (!json_member(event, "kind", &member) && !json_integer(member, &kind) && kind == ROOM_SIGNAL_KIND) {
		if (!json_member(event, "created_at", &member) && !json_integer(member, &at))
			lobby_event(d, event, at);
		return;
	}
	if (json_member(event, "kind", &member) || json_integer(member, &kind) || kind != DIRECTORY_KIND ||
		json_member(event, "created_at", &member) || json_integer(member, &at) ||
		json_member(event, "pubkey", &member) || json_string(member, publisher, sizeof publisher) != 64 ||
		json_member(event, "tags", &tags))
		return;
	const int64_t now = plat_unix_time();
	if (at > now + 120 || at < now - DIRECTORY_KEPT_SECONDS)
		return;
	record next = { 0 };
	int has_title = 0;
	memcpy(next.publisher, publisher, 16);
	next.at = at;
	next.lobby = 1;
	next.players = 1;
	for (size_t i = 0; i < 16 && !json_item(tags, i, &tag); i++) {
		if (json_item(tag, 0, &item) || json_string(item, name, sizeof name) < 0 || json_item(tag, 1, &item) ||
			json_string(item, value, sizeof value) < 0)
			continue;
		if (!strcmp(name, "d"))
			has_title = !parse_hex32(value, &next.title);
		else if (!strcmp(name, "title"))
			clean(next.name, sizeof next.name, value);
		else if (!strcmp(name, "lobby"))
			next.lobby = parse_count(value);
		else if (!strcmp(name, "players"))
			next.players = parse_count(value);
		else if (!strcmp(name, "code") && directory_code_valid(value))
			strcpy(next.code, value);
		else if (!strcmp(name, "name"))
			clean(next.label, sizeof next.label, value);
		else if (!strcmp(name, "status"))
			next.hosting = !strcmp(value, "hosting");
	}
	if (!has_title || !next.title)
		return;
	if (next.players > 64)
		next.players = 64;
	if (!next.code[0])
		next.label[0] = 0;
	plat_lock(d->mutex);
	int slot = -1, oldest = 0;
	for (int i = 0; i < d->count; i++) {
		if (d->record[i].title == next.title && !strcmp(d->record[i].publisher, next.publisher))
			slot = i;
		if (d->record[i].at < d->record[oldest].at)
			oldest = i;
	}
	if (slot < 0)
		slot = d->count < RECORDS ? d->count++ : d->record[oldest].at < next.at ? oldest : -1;
	else if (d->record[slot].at >= next.at)
		slot = -1; // A relay handing over an older one after a newer.
	if (slot >= 0)
		d->record[slot] = next;
	plat_unlock(d->mutex);
}

directory *directory_open(const char *const *urls, int count)
{
	directory *d = plat_alloc(sizeof *d);
	if (!d)
		return NULL;
	memset(d, 0, sizeof *d);
	d->mutex = plat_mutex_new();
	d->relays = relays_start(urls, count, (relay_handlers){ request, event, d });
	if (!d->relays) {
		plat_free(d);
		return NULL;
	}
	return d;
}

int directory_relays_up(directory *d)
{
	return relays_up(d->relays);
}

void directory_publish(directory *d, const char *message, size_t length)
{
	relays_publish(d->relays, message, length);
}

// A host's own lobby has a row of its own while it is there; after that its record is part of its title's past.
static const char *row_code(const record *r, int64_t now)
{
	return r->hosting && now - r->at <= DIRECTORY_FRESH_SECONDS ? r->code : "";
}

int directory_lobbies(directory *d, int64_t now, uint32_t title, directory_lobby *out, int max)
{
	int count = 0;
	plat_lock(d->mutex);
	for (int i = 0; i < d->count; i++) {
		const record *r = &d->record[i];
		const char *const code = row_code(r, now);
		if (r->title != title || !code[0])
			continue;
		int at = -1;
		for (int l = 0; l < count && at < 0; l++)
			if (!strcmp(out[l].code, code))
				at = l;
		if (at < 0 && count < max)
			at = count++;
		else if (at < 0 || out[at].at >= r->at)
			continue;
		strcpy(out[at].code, code);
		strcpy(out[at].label, r->label);
		out[at].players = r->players;
		out[at].at = r->at;
	}
	plat_unlock(d->mutex);
	for (int i = 1; i < count; i++)
		for (int j = i; j > 0 && (out[j].players > out[j - 1].players ||
			(out[j].players == out[j - 1].players && strcmp(out[j].code, out[j - 1].code) < 0)); j--) {
			const directory_lobby swap = out[j];
			out[j] = out[j - 1];
			out[j - 1] = swap;
		}
	return count;
}

int directory_games(directory *d, int64_t now, directory_game *out, int max)
{
	int count = 0;
	plat_lock(d->mutex);
	for (int i = 0; i < d->count; i++) {
		const record *r = &d->record[i];
		int at = -1;
		if (r->title >> 24 == DIRECTORY_TEST_TITLES && !directory_lists_tests)
			continue;
		const char *const code = row_code(r, now);
		for (int g = 0; g < count && at < 0; g++)
			if (out[g].title == r->title && !strcmp(out[g].code, code))
				at = g;
		if (at < 0) {
			if (count == max) { // Full: this title replaces the one hosted longest ago, if it is later.
				int last = 0;
				for (int g = 1; g < count; g++)
					if (out[g].at < out[last].at)
						last = g;
				int64_t latest = 0;
				for (int j = 0; j < d->count; j++)
					if (d->record[j].title == r->title && !strcmp(row_code(&d->record[j], now), code) &&
						d->record[j].at > latest)
						latest = d->record[j].at;
				if (latest <= out[last].at)
					continue;
				at = last;
			} else {
				at = count++;
			}
			memset(&out[at], 0, sizeof out[at]);
			out[at].title = r->title;
			strcpy(out[at].code, code);
			if (code[0])
				strcpy(out[at].label, r->label);
			// All of this title's records: the latest names it, and the hosts there now are counted, each
			// lobby once by its largest claim.
			uint32_t lobby_players[9] = { 0 }, lobby_hosts[9] = { 0 };
			for (int j = 0; j < d->count; j++) {
				const record *o = &d->record[j];
				if (o->title != r->title)
					continue;
				// The game's name from any of its records; the rest from this row's own.
				if (!out[at].name[0] && o->name[0])
					strcpy(out[at].name, o->name);
				if (strcmp(row_code(o, now), code))
					continue;
				if (o->at > out[at].at) {
					out[at].at = o->at;
					if (o->name[0])
						strcpy(out[at].name, o->name);
				}
				if (!out[at].name[0] && o->name[0])
					strcpy(out[at].name, o->name);
				if (o->hosting && now - o->at <= DIRECTORY_FRESH_SECONDS) {
					const uint32_t lobby = o->lobby >= 1 && o->lobby <= 8 ? o->lobby : 1;
					out[at].hosting = 1;
					lobby_hosts[lobby]++;
					if (o->players > lobby_players[lobby])
						lobby_players[lobby] = o->players;
				}
			}
			out[at].lobby = 1;
			for (int l = 8; l >= 1; l--) {
				out[at].players += lobby_players[l];
				if (lobby_players[l])
					out[at].lobby = (uint32_t)l;
			}
			// Counted, where this reader listens to the lobby: what the hosts say of themselves is then not used,
			// except that each host is there, announcing itself or not.
			const int heard = watch_count(d, out[at].title, out[at].lobby, out[at].code);
			if (heard >= 0) {
				const uint32_t hosts = lobby_hosts[out[at].lobby];
				out[at].players = (uint32_t)heard > hosts ? (uint32_t)heard : hosts;
				out[at].counted = 1;
			}
		}
	}
	plat_unlock(d->mutex);
	// Few: an insertion sort. The ones hosted now first, then the latest.
	for (int i = 1; i < count; i++)
		for (int j = i; j > 0 && (out[j].hosting > out[j - 1].hosting ||
			(out[j].hosting == out[j - 1].hosting && out[j].at > out[j - 1].at)); j--) {
			const directory_game swap = out[j];
			out[j] = out[j - 1];
			out[j - 1] = swap;
		}
	watch_update(d, out, count);
	return count;
}

void directory_close(directory *d)
{
	relays_stop(d->relays);
	plat_free(d);
}
