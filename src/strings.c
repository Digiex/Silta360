// See strings.h.
#define STRINGS_TABLES
#include "strings.h"

#include <string.h>

static const char *loaded[STR_COUNT];

const char *str_english(int id)
{
	return id >= 0 && id < STR_COUNT ? STRINGS_ENGLISH[id] : "";
}

const char *str(int id)
{
	return id >= 0 && id < STR_COUNT && loaded[id] ? loaded[id] : str_english(id);
}

// Which of {0} and {1} a text has, as bits, with 4 for anything else in braces that looks like a placeholder.
static int placeholders(const char *text)
{
	int found = 0;
	for (; *text; text++)
		if (text[0] == '{' && text[1] >= '0' && text[1] <= '9' && text[2] == '}')
			found |= text[1] <= '1' ? 1 << (text[1] - '0') : 4;
	return found;
}

int str_use(char *data, uint32_t bytes)
{
	int taken = 0;
	memset(loaded, 0, sizeof loaded);
	if (!data)
		return 0;
	for (uint32_t at = 0; at < bytes;) {
		char *const line = data + at;
		uint32_t length = 0;
		while (at + length < bytes && line[length] != '\n' && line[length] != '\r' && line[length])
			length++;
		at += length + 1;
		line[length] = 0;
		char *const equals = strchr(line, '=');
		if (line[0] == '#' || !equals || !equals[1])
			continue;
		*equals = 0;
		// A byte order mark before the first name.
		const char *const name = (uint8_t)line[0] == 0xEF && (uint8_t)line[1] == 0xBB && (uint8_t)line[2] == 0xBF ? line + 3 : line;
		for (int id = 0; id < STR_COUNT; id++)
			if (!strcmp(name, STRINGS_NAMES[id])) {
				if (placeholders(equals + 1) == placeholders(STRINGS_ENGLISH[id])) {
					loaded[id] = equals + 1;
					taken++;
				}
				break;
			}
	}
	return taken;
}

uint32_t str_format(char *out, uint32_t size, const char *text, const char *first, const char *second)
{
	uint32_t at = 0;
	if (!size)
		return 0;
	for (; *text; text++) {
		const char *piece = text;
		uint32_t length = 1;
		if (text[0] == '{' && (text[1] == '0' || text[1] == '1') && text[2] == '}') {
			piece = text[1] == '0' ? first : second;
			piece = piece ? piece : "";
			length = (uint32_t)strlen(piece);
			text += 2;
		}
		if (at + length > size - 1)
			length = size - 1 - at;
		memcpy(out + at, piece, length);
		at += length;
		if (at == size - 1)
			break;
	}
	// Not through the middle of a character.
	while (at && ((uint8_t)out[at - 1] & 0xC0) == 0x80 && *text)
		at--;
	if (at && (uint8_t)out[at - 1] >= 0xC0 && *text)
		at--;
	out[at] = 0;
	return at;
}

static int add(char out[STRINGS_CANDIDATES][STRINGS_CODE_BYTES], int count, const char *code, const char *country)
{
	char made[STRINGS_CODE_BYTES * 2];
	const size_t length = strlen(code), more = country ? strlen(country) + 1 : 0;
	if (length + more >= sizeof made)
		return count;
	memcpy(made, code, length + 1);
	if (country) {
		made[length] = '-';
		memcpy(made + length + 1, country, more);
	}
	if (!made[0] || strlen(made) >= STRINGS_CODE_BYTES || count >= STRINGS_CANDIDATES)
		return count;
	for (int i = 0; i < count; i++)
		if (!strcmp(out[i], made))
			return count;
	strcpy(out[count], made);
	return count + 1;
}

int str_candidates(const char *picked, uint32_t language, uint32_t country, char out[STRINGS_CANDIDATES][STRINGS_CODE_BYTES])
{
	// The console's numbers for its languages and countries.
	static const char *const LANGUAGES[] = { "", "en", "ja", "de", "fr", "es", "it", "ko", "zh-hant", "pt", "zh-hans", "pl",
		"ru", "sv", "tr", "nb", "nl", "zh-hans" };
	static const char *const COUNTRIES[] = { "", "au", "at", "be", "br", "ca", "cl", "cn", "co", "cz", "dk", "fi", "fr", "de",
		"gr", "hk", "hu", "in", "ie", "it", "jp", "kr", "mx", "nl", "nz", "no", "pl", "pt", "sg", "sk", "za", "es", "se", "ch",
		"tw", "gb", "us", "ru", "", "tr", "ar", "sa", "il", "ae" };
	// Countries whose language comes before the console's: Sweden's and Norway's, and those whose language the
	// console has no menus in.
	static const struct {
		uint8_t country;
		const char *code;
	} OWN[] = { { 32, "sv" }, { 25, "nb" }, { 10, "da" }, { 11, "fi" }, { 14, "el" }, { 16, "hu" }, { 29, "sk" }, { 9, "cs" } };
	int count = 0;
	if (picked && picked[0]) {
		char base[STRINGS_CODE_BYTES] = "";
		count = add(out, count, strlen(picked) < STRINGS_CODE_BYTES ? picked : "", NULL);
		// A country's variant falls back on its language, except Chinese, whose two are different scripts.
		const char *const dash = strchr(picked, '-');
		if (dash && strncmp(picked, "zh", 2) && (uint32_t)(dash - picked) < sizeof base) {
			memcpy(base, picked, (size_t)(dash - picked));
			count = add(out, count, base, NULL);
		}
		return count;
	}
	for (uint32_t i = 0; i < sizeof OWN / sizeof OWN[0]; i++)
		if (OWN[i].country == country)
			count = add(out, count, OWN[i].code, NULL);
	const char *const code = language < sizeof LANGUAGES / sizeof LANGUAGES[0] ? LANGUAGES[language] : "";
	const char *const place = country < sizeof COUNTRIES / sizeof COUNTRIES[0] ? COUNTRIES[country] : "";
	if (code[0] && place[0] && !strchr(code, '-'))
		count = add(out, count, code, place);
	return add(out, count, code, NULL);
}

void str_widen(uint16_t *out, uint32_t chars, const char *text)
{
	uint32_t at = 0;
	for (const uint8_t *p = (const uint8_t *)(text ? text : ""); *p && at < chars;) {
		uint32_t c = *p++;
		int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
		if (more)
			c &= 0x3F >> more;
		for (; more && (*p & 0xC0) == 0x80; more--)
			c = c << 6 | (*p++ & 0x3F);
		if (c < 0x10000 && !more)
			out[at++] = (uint16_t)c;
	}
	out[at] = 0;
}
