// The public directory of games being hosted: one readable Nostr entry per host and title, kept by the relays.
// A host in a game's public lobby publishes it; anyone can read them all with one request. Rooms with names of
// the players' own are never published.
#ifndef LINK_DIRECTORY_H
#define LINK_DIRECTORY_H
#include <stddef.h>
#include <stdint.h>

#include "nostr.h"
#include "util.h"

enum {
	DIRECTORY_KIND = 31360,          // Addressable: a relay keeps the latest per publisher and title.
	DIRECTORY_NAME_BYTES = 40,
	DIRECTORY_CODE_CHARS = 5,        // A lobby's code: letters, made by its host, said to friends.
	DIRECTORY_CODE_BYTES = 8,
	DIRECTORY_LABEL_BYTES = 32,      // The name its host typed for it.
	DIRECTORY_REFRESH_SECONDS = 120, // A host publishes its entry again this often.
	DIRECTORY_FRESH_SECONDS = 330,   // An entry older than this is no longer a host waiting, only history.
	DIRECTORY_KEPT_SECONDS = 3 * 24 * 3600,
	DIRECTORY_COUNTED = 3,           // The first titles of the list have the players in their lobbies counted.
	DIRECTORY_TEST_TITLES = 0xF0, // Titles F0000000 to F0FFFFFF are for tests: not listed unless asked for.
};

// The relay message publishing an entry, into |out|; 0 when it fit. |name| may be empty. |players| counts the host.
// |code| and |label| are the host's own lobby; with an empty code the entry is for the game's shared lobby |lobby|.
int directory_entry(buffer *out, const nostr_keys *keys, int64_t now, uint32_t title, const char *name,
	uint32_t lobby, const char *code, const char *label, uint32_t players, int hosting);

typedef struct {
	uint32_t title;
	uint32_t players;                // In the lobbies of hosts that are there now; 0 when none is.
	int hosting;                     // A host is there now.
	uint32_t lobby;                  // The first of its lobbies with a host in it now; 1 when none has.
	int counted;                     // |players| was counted in that lobby by this reader, not taken from the hosts.
	int64_t at;                      // When the title was last hosted, in Unix time.
	char name[DIRECTORY_NAME_BYTES]; // As its latest host gave it: text of a stranger's.
	char code[DIRECTORY_CODE_BYTES]; // A host's own lobby that is there now; "" for the game's shared lobbies.
	char label[DIRECTORY_LABEL_BYTES]; // That lobby's name: text of a stranger's.
} directory_game;

// A host's own lobby of one game, there now.
typedef struct {
	char code[DIRECTORY_CODE_BYTES];
	char label[DIRECTORY_LABEL_BYTES];
	uint32_t players;
	int64_t at;
} directory_lobby;

typedef struct directory directory;
directory *directory_open(const char *const *relays, int count);
int directory_relays_up(directory *d);
void directory_publish(directory *d, const char *message, size_t length);
// The games: one row for each host's own lobby that is there now, and one for each title's shared lobbies and its
// past. Those hosted now first and then the latest hosted: up to |max| into |out|; how many were written.
// For the first DIRECTORY_COUNTED of them the players are counted: the reader listens to the lobby's announcements
// (nothing is sent there). A host that waits does not announce itself, so each lobby counts at least its hosts.
int directory_games(directory *d, int64_t now, directory_game *out, int max);
// The hosts' own lobbies of |title| that are there now, the fullest first: up to |max| into |out|.
int directory_lobbies(directory *d, int64_t now, uint32_t title, directory_lobby *out, int max);
// The name of a title's public lobby, as a room: |out| has room for 40 characters. With a code it is that host's
// lobby, "Silta360 lobby TITLE CODE"; without, the game's shared lobby |lobby|.
void directory_lobby_name(uint32_t title, uint32_t lobby, const char *code, char *out);
// Whether |text| is a lobby code; and a new one, into |out|.
int directory_code_valid(const char *text);
void directory_code_make(char out[DIRECTORY_CODE_BYTES]);
void directory_close(directory *d);
extern int directory_lists_tests; // Set to list the titles kept for tests too.
#endif
