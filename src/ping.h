// The System Link ping limit: a game refuses hosts that answer a search too slowly, which over the internet is
// most of them. Launchers have an option that removes the limit; this does the same where none has. Console only.
#pragma once

enum {
	PING_UNKNOWN = 0, // this kernel build is not in the table, or the system module is not where the table says
	PING_ALREADY = 1, // other software has removed the limit; nothing written, nothing to put back
	PING_REMOVED = 2, // removed here
	PING_DIFFERENT = 3, // the instruction is neither the stock one nor the removed one; nothing written
	PING_FAILED = 4,   // the write did not land
};

// One of the values above. Writes at most one instruction, and only over the stock instruction of a known build.
int ping_limit_remove(void);

// Puts the instruction back if this removed it and nothing has changed it since. 0 when nothing of ours is left.
int ping_limit_restore(void);
