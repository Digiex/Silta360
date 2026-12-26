#include "directory.h"

#include <string.h>

#include "plat.h"
#include "relay.h"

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

int directory_entry(buffer *out, const nostr_keys *keys, int64_t now, uint32_t title, const char *name,
	uint32_t lobby, uint32_t players, int hosting)
{
	char id[9], shown[DIRECTORY_NAME_BYTES], lobby_text[12], players_text[12], expiry[24], text[200];
	put_hex32(id, title);
	clean(shown, sizeof shown, name ? name : "");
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
		if (lobby > 1) {
			put(&sentence, " ");
			put(&sentence, lobby_text);
		}
	}
	put(&sentence, ".");
	text[sentence.length] = 0;

	const nostr_tag tags[] = {
		{ "d", id },
		{ "title", shown },
		{ "lobby", lobby_text },
		{ "players", players_text },
		{ "status", hosting ? "hosting" : "ended" },
		{ "expiration", expiry },
		{ "alt", text },
	};
	return nostr_event_tags(out, keys, now, DIRECTORY_KIND, tags, (int)(sizeof tags / sizeof tags[0]), text);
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
} record;

struct directory {
	relays *relays;
	plat_mutex *mutex;
	record record[RECORDS];
	int count;
};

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
		else if (!strcmp(name, "status"))
			next.hosting = !strcmp(value, "hosting");
	}
	if (!has_title || !next.title)
		return;
	if (next.players > 64)
		next.players = 64;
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

int directory_games(directory *d, int64_t now, directory_game *out, int max)
{
	int count = 0;
	plat_lock(d->mutex);
	for (int i = 0; i < d->count; i++) {
		const record *r = &d->record[i];
		int at = -1;
		if (r->title >> 24 == DIRECTORY_TEST_TITLES && !directory_lists_tests)
			continue;
		for (int g = 0; g < count && at < 0; g++)
			if (out[g].title == r->title)
				at = g;
		if (at < 0) {
			if (count == max) { // Full: this title replaces the one hosted longest ago, if it is later.
				int last = 0;
				for (int g = 1; g < count; g++)
					if (out[g].at < out[last].at)
						last = g;
				int64_t latest = 0;
				for (int j = 0; j < d->count; j++)
					if (d->record[j].title == r->title && d->record[j].at > latest)
						latest = d->record[j].at;
				if (latest <= out[last].at)
					continue;
				at = last;
			} else {
				at = count++;
			}
			memset(&out[at], 0, sizeof out[at]);
			out[at].title = r->title;
			// All of this title's records: the latest names it, and the hosts there now are counted, each
			// lobby once by its largest claim.
			uint32_t lobby_players[9] = { 0 };
			for (int j = 0; j < d->count; j++) {
				const record *o = &d->record[j];
				if (o->title != r->title)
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
	return count;
}

void directory_close(directory *d)
{
	relays_stop(d->relays);
	plat_free(d);
}
