#include "ask.h"

#include <stddef.h>

#include "xsdk/kernel.h"

#include "plat.h"

enum { STILL_UP = 997, TYPED_CHARS = 64 };

static XAM_OVERLAPPED overlapped;
static uint32_t pressed;
static int waiting, typing, abandoned;
// The system reads these while the dialog is up: they must outlive the call.
static uint16_t wide_title[ASK_TITLE_CHARS + 1], wide_text[ASK_TEXT_CHARS + 1], wide_initial[TYPED_CHARS + 1];
static uint16_t wide_buttons[ASK_BUTTONS][ASK_BUTTON_CHARS + 1], typed[TYPED_CHARS + 1];
static const uint16_t *button_list[ASK_BUTTONS];

// UTF-8 to UTF-16, characters outside the basic plane left out.
static void widen(uint16_t *out, uint32_t chars, const char *text)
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

static int started(uint32_t result, const char *what)
{
	if (result != STILL_UP) {
		plat_log("ask: the %s was NOT shown: %u", what, (unsigned)result);
		return 1;
	}
	waiting = 1;
	return 0;
}

static void clear(void)
{
	overlapped = (XAM_OVERLAPPED) { 0 };
	overlapped.result = STILL_UP;
	pressed = 0;
}

int ask_choice(const char *title, const char *text, const char *const *buttons, int count)
{
	if (waiting || count < 1 || count > ASK_BUTTONS)
		return 1;
	widen(wide_title, ASK_TITLE_CHARS, title);
	widen(wide_text, ASK_TEXT_CHARS, text);
	for (int i = 0; i < count; i++) {
		widen(wide_buttons[i], ASK_BUTTON_CHARS, buttons[i]);
		button_list[i] = wide_buttons[i];
	}
	clear();
	typing = 0;
	return started(
		XamShowMessageBoxUI(0xFF, wide_title, wide_text, (uint32_t)count, button_list, 0, 0, &pressed, &overlapped),
		"message box");
}

int ask_text(const char *title, const char *description, const char *initial)
{
	if (waiting)
		return 1;
	widen(wide_title, ASK_TITLE_CHARS, title);
	widen(wide_text, ASK_TEXT_CHARS, description);
	widen(wide_initial, TYPED_CHARS, initial);
	typed[0] = 0;
	clear();
	typing = 1;
	return started(
		XamShowKeyboardUI(0xFF, 0, wide_initial, wide_title, wide_text, typed, TYPED_CHARS + 1, &overlapped), "keyboard");
}

int ask_waiting(void)
{
	return waiting;
}

void ask_abandon(void)
{
	abandoned = waiting;
}

int ask_poll(char *text, uint32_t text_bytes)
{
	if (waiting && abandoned) {
		// What the system still holds of the question is static memory: it may write there late, harmlessly.
		waiting = abandoned = 0;
		return ASK_CANCELLED;
	}
	if (!waiting || overlapped.result == STILL_UP)
		return ASK_PENDING;
	waiting = 0;
	if (overlapped.result != 0)
		return ASK_CANCELLED;
	if (!typing)
		return pressed < ASK_BUTTONS ? (int)pressed : ASK_CANCELLED;
	uint32_t at = 0;
	for (uint32_t i = 0; text && typed[i] && at + 4 < text_bytes; i++) {
		const uint32_t c = typed[i];
		if (c < 0x80) {
			text[at++] = (char)c;
		} else if (c < 0x800) {
			text[at++] = (char)(0xC0 | c >> 6);
			text[at++] = (char)(0x80 | (c & 0x3F));
		} else if (c < 0xD800 || c >= 0xE000) {
			text[at++] = (char)(0xE0 | c >> 12);
			text[at++] = (char)(0x80 | (c >> 6 & 0x3F));
			text[at++] = (char)(0x80 | (c & 0x3F));
		}
	}
	if (text && text_bytes)
		text[at] = 0;
	return 0;
}
