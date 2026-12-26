// Whether a game on this console hosts a System Link session, from the system calls a host makes. Console only.
#pragma once

#include <stdint.h>

// 0 when the calls are watched from now on; else why not (hook.h), and nothing was changed.
int host_watch_start(void);
// 0 when the system is as it was; 1 when it could not be put back, and this code must stay loaded.
int host_watch_stop(void);
int host_watching(void);

// 1 while a session key this console made is registered: a game here hosts.
int host_hosting(void);
// Forgets the keys: the game that made them has ended.
void host_forget(void);

// Calls seen since the watch started, for the log.
typedef struct {
	uint32_t made, registered, unregistered;
} host_counts;
host_counts host_seen(void);
