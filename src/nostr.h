// Nostr events as xenia's rooms use them: NIP-01 events signed with BIP-340, content sealed with a shared key.
#ifndef LINK_NOSTR_H
#define LINK_NOSTR_H
#include <stddef.h>
#include <stdint.h>

#include "util.h"

enum { NOSTR_SEAL_OVERHEAD = 28 }; // A 12-byte nonce and a 16-byte tag.

typedef struct {
	uint8_t secret[32];
	uint8_t public_key[32]; // X-only.
} nostr_keys;

int nostr_keys_generate(nostr_keys *keys); // 0 when made.

// HKDF-SHA256 of |secret| for |label|, without a salt.
void nostr_derive(uint8_t out[32], const uint8_t *secret, size_t secret_bytes, const char *label);

// AES-256-GCM under |key| with a random nonce, as base64 into |out|. |context| is authenticated, not sent.
// 0 when it fit.
int nostr_seal(buffer *out, const uint8_t key[32], const uint8_t *plain, size_t plain_bytes, const char *context);
// The plain bytes into |out| with a zero after them; their count, or -1 when it doesn't open or fit.
int nostr_open(uint8_t *out, size_t size, const uint8_t key[32], const char *sealed, size_t sealed_length,
	const char *context);

// A signed event with these tags as the relay message ["EVENT",{...}] into |out|. 0 when it fit.
typedef struct {
	const char *name, *value;
} nostr_tag;
int nostr_event_tags(buffer *out, const nostr_keys *keys, int64_t created_at, uint32_t kind, const nostr_tag *tags,
	int tag_count, const char *content);
// A signed event with one tag as the relay message ["EVENT",{...}] into |out|. 0 when it fit.
int nostr_event_message(buffer *out, const nostr_keys *keys, int64_t created_at, uint32_t kind, const char *tag_name,
	const char *tag_value, const char *content);
// ["REQ","<subscription>",{"kinds":[kind],"#<tag>":["<value>"],"since":since}]
int nostr_request_message(buffer *out, const char *subscription, uint32_t kind, char tag_name, const char *tag_value,
	int64_t since);
#endif
