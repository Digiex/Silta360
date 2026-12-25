// Small text helpers shared by the Nostr and room code.
#ifndef LINK_UTIL_H
#define LINK_UTIL_H
#include <stddef.h>
#include <stdint.h>

void hex_encode(char *out, const uint8_t *bytes, size_t count); // Writes 2 * count characters and a zero.
int hex_decode(uint8_t *out, const char *text, size_t count);  // count bytes from 2 * count digits; 0 when valid.

// A growing text with a fixed limit. Appends past the limit set |overflow| and are dropped.
typedef struct {
	char *text;
	size_t length, size;
	int overflow;
} buffer;
void put(buffer *b, const char *text);
void put_bytes(buffer *b, const char *text, size_t length);
void put_number(buffer *b, int64_t value);
void put_json_string(buffer *b, const char *text, size_t length); // Quoted and escaped.

// A JSON value inside a text that is not changed: where it starts and its length.
typedef struct {
	const char *at;
	size_t length;
} json;
int json_parse(json *out, const char *text, size_t length); // The first value of |text|; 0 when well formed.
int json_member(json object, const char *name, json *out);   // 0 when |object| is an object with that member.
int json_item(json array, size_t index, json *out);          // 0 when |array| is an array that long.
int json_is_string(json value);
// The string's text with escapes resolved, into |out| with a zero after it. The length, or -1 if it doesn't fit.
int json_string(json value, char *out, size_t size);
int json_integer(json value, int64_t *out);
#endif
