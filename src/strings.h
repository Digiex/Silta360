// The plugin's texts for the player. English is built in; another language comes from a file beside the plugin,
// lang\silta360.<code>.txt, one "Name=text" line for each text (tools/strings.py writes them). A text the file
// lacks, or one whose placeholders differ from English's, is shown in English.
#pragma once

#include <stdint.h>

#include "strings_gen.h"

enum { STRINGS_CODE_BYTES = 12, STRINGS_CANDIDATES = 4 };

// The text in the loaded language, or in English.
const char *str(int id);
const char *str_english(int id);

// The text with {0} and {1} replaced, cut at a character's boundary to fit; the bytes written, without the 0.
uint32_t str_format(char *out, uint32_t size, const char *text, const char *first, const char *second);

// Takes a language file's contents, which are changed in place and must stay, in a buffer of at least one byte
// more than bytes; data NULL goes back to English.
// The texts taken.
int str_use(char *data, uint32_t bytes);

// The languages to look for, best first: the one picked ("" for the console's), or the console's as its own apps
// choose: the country's language where the console has no menus in it, then the menus' language with the country,
// then alone. language and country are the console's numbers for them. How many were written.
int str_candidates(const char *picked, uint32_t language, uint32_t country, char out[STRINGS_CANDIDATES][STRINGS_CODE_BYTES]);

// UTF-8 to 16-bit units, at most chars of them and a 0; characters outside the basic plane are left out.
void str_widen(uint16_t *out, uint32_t chars, const char *text);
