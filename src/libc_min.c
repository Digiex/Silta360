// The few C library functions the plugin's code calls, written plainly: xsdk's C library is built for titles
// (floating point and vector registers), which a system plugin's threads must not touch.
#include <stddef.h>
#include <stdint.h>

void *memcpy(void *to, const void *from, size_t bytes)
{
	uint8_t *out = to;
	const uint8_t *in = from;
	while (bytes--)
		*out++ = *in++;
	return to;
}

void *memmove(void *to, const void *from, size_t bytes)
{
	uint8_t *out = to;
	const uint8_t *in = from;
	if (out <= in || out >= in + bytes) {
		while (bytes--)
			*out++ = *in++;
	} else {
		while (bytes--)
			out[bytes] = in[bytes];
	}
	return to;
}

void *memset(void *to, int value, size_t bytes)
{
	uint8_t *out = to;
	while (bytes--)
		*out++ = (uint8_t)value;
	return to;
}

int memcmp(const void *a, const void *b, size_t bytes)
{
	const uint8_t *x = a, *y = b;
	for (; bytes--; x++, y++)
		if (*x != *y)
			return *x - *y;
	return 0;
}

void *memchr(const void *in, int value, size_t bytes)
{
	for (const uint8_t *at = in; bytes--; at++)
		if (*at == (uint8_t)value)
			return (void *)at;
	return NULL;
}

size_t strlen(const char *text)
{
	const char *at = text;
	while (*at)
		at++;
	return (size_t)(at - text);
}

int strcmp(const char *a, const char *b)
{
	for (; *a && *a == *b; a++, b++) {
	}
	return (uint8_t)*a - (uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t bytes)
{
	for (; bytes && *a && *a == *b; a++, b++, bytes--) {
	}
	return bytes ? (uint8_t)*a - (uint8_t)*b : 0;
}

char *strchr(const char *text, int value)
{
	for (;; text++) {
		if (*text == (char)value)
			return (char *)text;
		if (!*text)
			return NULL;
	}
}

char *strstr(const char *text, const char *part)
{
	const size_t length = strlen(part);
	for (; *text; text++)
		if (!strncmp(text, part, length))
			return (char *)text;
	return length ? NULL : (char *)text;
}

char *strcpy(char *to, const char *from)
{
	char *out = to;
	while ((*out++ = *from++)) {
	}
	return to;
}

char *strncpy(char *to, const char *from, size_t bytes)
{
	size_t i = 0;
	for (; i < bytes && from[i]; i++)
		to[i] = from[i];
	for (; i < bytes; i++)
		to[i] = 0;
	return to;
}

size_t strcspn(const char *text, const char *stops)
{
	size_t length = 0;
	while (text[length] && !strchr(stops, text[length]))
		length++;
	return length;
}
