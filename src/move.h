// Moving a file within the running title's folder, for an app that replaces its own files while it runs.
#ifndef SILTA_MOVE_H
#define SILTA_MOVE_H

#include <stdint.h>

// Renames |from| to |to|, both paths from the running title's folder with backslashes; the folders of |to| must
// exist. The file may be in use, the running program itself included: the console renames such a file, and the
// program goes on from the renamed one. With |replace|, a file at |to| is replaced. 0, or the kernel's status
// (negative); -1 for paths it cannot take.
int32_t silta_move(const char *from, const char *to, int32_t replace);

#endif
