// Questions put to the player with the system's own dialogs, over whatever is running. One at a time; the answer is
// collected later with ask_poll, so the plugin's thread never waits for the player.
#pragma once

#include <stdint.h>

enum {
	ASK_BUTTONS = 3,      // the most buttons a system message box takes
	ASK_BUTTON_CHARS = 32,
	ASK_TITLE_CHARS = 32,
	ASK_TEXT_CHARS = 256,
	ASK_PENDING = -2,
	ASK_CANCELLED = -1,
};

// A message box with up to ASK_BUTTONS buttons. 0 when it is up, nonzero when the system refused (another dialog is
// up, or a question is still waiting).
int ask_choice(const char *title, const char *text, const char *const *buttons, int count);
// The on-screen keyboard. 0 when it is up.
int ask_text(const char *title, const char *description, const char *initial);
// ASK_PENDING while the dialog is up or nothing was asked; then, once, the pressed button's number (0 for a typed
// text, which is copied to text as UTF-8 when text is given) or ASK_CANCELLED.
int ask_poll(char *text, uint32_t text_bytes);
// Whether a question is on screen.
int ask_waiting(void);
// Gives up on the question that waits: the title it was asked over has ended, and the system may have taken the
// dialog down without ever answering. The next ask_poll says cancelled.
void ask_abandon(void);
