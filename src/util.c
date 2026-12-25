#include "util.h"

#include <string.h>

static const char digits[] = "0123456789abcdef";

void hex_encode(char *out, const uint8_t *bytes, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		*out++ = digits[bytes[i] >> 4];
		*out++ = digits[bytes[i] & 15];
	}
	*out = 0;
}

static int hex_digit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

int hex_decode(uint8_t *out, const char *text, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		const int high = hex_digit(text[2 * i]);
		const int low = high < 0 ? -1 : hex_digit(text[2 * i + 1]);
		if (low < 0)
			return -1;
		out[i] = (uint8_t)(high << 4 | low);
	}
	return 0;
}

void put_bytes(buffer *b, const char *text, size_t length)
{
	if (b->overflow || length >= b->size - b->length) {
		b->overflow = 1;
		return;
	}
	memcpy(b->text + b->length, text, length);
	b->length += length;
	b->text[b->length] = 0;
}

void put(buffer *b, const char *text)
{
	put_bytes(b, text, strlen(text));
}

void put_number(buffer *b, int64_t value)
{
	char text[24];
	size_t at = sizeof text;
	uint64_t rest = value < 0 ? (uint64_t)0 - (uint64_t)value : (uint64_t)value;
	do {
		text[--at] = (char)('0' + rest % 10);
		rest /= 10;
	} while (rest);
	if (value < 0)
		text[--at] = '-';
	put_bytes(b, text + at, sizeof text - at);
}

void put_json_string(buffer *b, const char *text, size_t length)
{
	put(b, "\"");
	for (size_t i = 0; i < length; i++) {
		const unsigned char c = (unsigned char)text[i];
		if (c == '"') {
			put(b, "\\\"");
		} else if (c == '\\') {
			put(b, "\\\\");
		} else if (c == '\n') {
			put(b, "\\n");
		} else if (c == '\r') {
			put(b, "\\r");
		} else if (c == '\t') {
			put(b, "\\t");
		} else if (c < 0x20) {
			const char escape[7] = { '\\', 'u', '0', '0', digits[c >> 4], digits[c & 15], 0 };
			put(b, escape);
		} else {
			put_bytes(b, text + i, 1);
		}
	}
	put(b, "\"");
}

static const char *skip_space(const char *at, const char *end)
{
	while (at < end && (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r'))
		at++;
	return at;
}

// The end of the value that starts at |at|, or NULL when it is not well formed. Depth is limited.
static const char *skip_value(const char *at, const char *end, int depth)
{
	if (at >= end || depth > 16)
		return NULL;
	if (*at == '"') {
		for (at++; at < end; at++) {
			if (*at == '\\') {
				at++;
			} else if (*at == '"') {
				return at + 1;
			}
		}
		return NULL;
	}
	if (*at == '{' || *at == '[') {
		const char close = *at == '{' ? '}' : ']';
		const int object = *at == '{';
		at = skip_space(at + 1, end);
		if (at < end && *at == close)
			return at + 1;
		for (;;) {
			if (object) {
				if (at >= end || *at != '"')
					return NULL;
				at = skip_value(at, end, depth + 1);
				if (!at)
					return NULL;
				at = skip_space(at, end);
				if (at >= end || *at != ':')
					return NULL;
				at = skip_space(at + 1, end);
			}
			at = skip_value(at, end, depth + 1);
			if (!at)
				return NULL;
			at = skip_space(at, end);
			if (at >= end)
				return NULL;
			if (*at == close)
				return at + 1;
			if (*at != ',')
				return NULL;
			at = skip_space(at + 1, end);
		}
	}
	const char *start = at;
	while (at < end && *at != ',' && *at != '}' && *at != ']' && *at != ' ' && *at != '\t' && *at != '\n' && *at != '\r')
		at++;
	return at > start ? at : NULL;
}

int json_parse(json *out, const char *text, size_t length)
{
	const char *end = text + length;
	const char *start = skip_space(text, end);
	const char *after = skip_value(start, end, 0);
	if (!after)
		return -1;
	out->at = start;
	out->length = (size_t)(after - start);
	return 0;
}

int json_member(json object, const char *name, json *out)
{
	const char *end = object.at + object.length;
	if (object.length < 2 || *object.at != '{')
		return -1;
	const size_t name_length = strlen(name);
	const char *at = skip_space(object.at + 1, end);
	while (at < end && *at == '"') {
		const char *key_end = skip_value(at, end, 1);
		if (!key_end)
			return -1;
		const int match = (size_t)(key_end - at) == name_length + 2 && !memcmp(at + 1, name, name_length);
		at = skip_space(key_end, end);
		if (at >= end || *at != ':')
			return -1;
		at = skip_space(at + 1, end);
		const char *value_end = skip_value(at, end, 1);
		if (!value_end)
			return -1;
		if (match) {
			out->at = at;
			out->length = (size_t)(value_end - at);
			return 0;
		}
		at = skip_space(value_end, end);
		if (at < end && *at == ',')
			at = skip_space(at + 1, end);
	}
	return -1;
}

int json_item(json array, size_t index, json *out)
{
	const char *end = array.at + array.length;
	if (array.length < 2 || *array.at != '[')
		return -1;
	const char *at = skip_space(array.at + 1, end);
	for (size_t i = 0; at < end && *at != ']'; i++) {
		const char *value_end = skip_value(at, end, 1);
		if (!value_end)
			return -1;
		if (i == index) {
			out->at = at;
			out->length = (size_t)(value_end - at);
			return 0;
		}
		at = skip_space(value_end, end);
		if (at < end && *at == ',')
			at = skip_space(at + 1, end);
	}
	return -1;
}

int json_is_string(json value)
{
	return value.length >= 2 && *value.at == '"';
}

static void put_utf8(char *out, size_t *length, uint32_t code)
{
	if (code < 0x80) {
		out[(*length)++] = (char)code;
	} else if (code < 0x800) {
		out[(*length)++] = (char)(0xC0 | code >> 6);
		out[(*length)++] = (char)(0x80 | (code & 0x3F));
	} else {
		out[(*length)++] = (char)(0xE0 | code >> 12);
		out[(*length)++] = (char)(0x80 | (code >> 6 & 0x3F));
		out[(*length)++] = (char)(0x80 | (code & 0x3F));
	}
}

int json_string(json value, char *out, size_t size)
{
	if (!json_is_string(value))
		return -1;
	const char *at = value.at + 1, *end = value.at + value.length - 1;
	size_t length = 0;
	while (at < end) {
		if (length + 4 >= size)
			return -1;
		if (*at != '\\') {
			out[length++] = *at++;
			continue;
		}
		if (++at >= end)
			return -1;
		const char c = *at++;
		if (c == 'n') {
			out[length++] = '\n';
		} else if (c == 'r') {
			out[length++] = '\r';
		} else if (c == 't') {
			out[length++] = '\t';
		} else if (c == 'b') {
			out[length++] = '\b';
		} else if (c == 'f') {
			out[length++] = '\f';
		} else if (c == 'u') {
			uint8_t pair[2];
			if (end - at < 4 || hex_decode(pair, at, 2))
				return -1;
			at += 4;
			put_utf8(out, &length, (uint32_t)(pair[0] << 8 | pair[1])); // Surrogates are not joined; signals hold none.
		} else {
			out[length++] = c; // The quote, the backslash and the slash.
		}
	}
	out[length] = 0;
	return (int)length;
}

int json_integer(json value, int64_t *out)
{
	const char *at = value.at, *end = value.at + value.length;
	if (at >= end)
		return -1;
	const int negative = *at == '-';
	if (negative)
		at++;
	if (at >= end || end - at > 18)
		return -1;
	int64_t result = 0;
	for (; at < end; at++) {
		if (*at < '0' || *at > '9')
			return -1;
		result = result * 10 + (*at - '0');
	}
	*out = negative ? -result : result;
	return 0;
}
