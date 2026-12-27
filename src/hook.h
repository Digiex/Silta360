// Watching a system function: a jump written over its first four instructions, and a bridge that runs those four
// and continues after them, so the function still works. Console only.
#pragma once

#include <stdint.h>

enum {
	HOOK_WORDS = 4, // instructions replaced
	// The most a bridge needs: each replaced instruction can be a conditional branch, which costs eight words
	// (the dispatch, a skip, and a six-word far jump that keeps r11), plus a six-word far jump back to the function.
	HOOK_BRIDGE_WORDS = 8 * HOOK_WORDS + 6,
};

typedef struct {
	uint32_t target; // 0 while not installed
	uint32_t handler;
	uint32_t before[HOOK_WORDS]; // what the jump replaced
	uint32_t *bridge; // executable memory of HOOK_BRIDGE_WORDS; call it as the function to run the original
} hook;

// 0 when installed. The handler is called in place of the function, with its arguments, on the caller's thread.
// Nothing is written unless everything can be: 1 the function cannot be moved (see hook.c), 2 the memory cannot
// be made writable.
int hook_install(hook *h, uint32_t target, void *handler, uint32_t *bridge);

// 0 when the function is as it was before. 1 when something else has changed the function since: then it is
// left alone, and the handler and bridge must stay where they are for as long as the console runs.
int hook_remove(hook *h);

// Writes instructions over code and checks that they landed: 0, or 2 when they did not.
int hook_write(uint32_t address, const uint32_t *words, int count);

// Executable memory for bridges: count of HOOK_BRIDGE_WORDS each.
enum { HOOK_BRIDGES = 6 };
extern uint32_t silta_hook_bridges[HOOK_BRIDGES * HOOK_BRIDGE_WORDS];
