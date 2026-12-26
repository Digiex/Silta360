#include "update.h"

#include <stdint.h>
#include <string.h>

#include "ws.h"

// Up to four numbers with dots between them, the whole of |text|. 0 when it is that.
static int parse(const char *text, uint32_t out[4])
{
	int count = 0;
	out[0] = out[1] = out[2] = out[3] = 0;
	for (;;) {
		if (*text < '0' || *text > '9' || count == 4)
			return -1;
		uint32_t value = 0;
		for (int digits = 0; *text >= '0' && *text <= '9'; text++, digits++) {
			if (digits == 6)
				return -1;
			value = value * 10 + (uint32_t)(*text - '0');
		}
		out[count++] = value;
		if (!*text)
			return 0;
		if (*text++ != '.')
			return -1;
	}
}

int update_newer(const char *location, const char *own, char *latest)
{
	static const char MARK[] = "/releases/tag/v";
	const char *tag = strstr(location, MARK);
	uint32_t theirs[4], ours[4];
	if (!tag)
		return 0;
	tag += sizeof MARK - 1;
	if (strlen(tag) >= 16 || parse(tag, theirs) || parse(own, ours))
		return 0;
	for (int i = 0; i < 4; i++)
		if (theirs[i] != ours[i]) {
			if (theirs[i] < ours[i])
				return 0;
			strcpy(latest, tag);
			return 1;
		}
	return 0;
}

int update_check(const char *url, const char *own, char *latest)
{
	char location[256];
	if (ws_http_redirect(url, location, sizeof location, 15000))
		return -1;
	return update_newer(location, own, latest);
}
