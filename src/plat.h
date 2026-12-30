// What the room code needs from the machine under it. Two backends: plat_win.c (a PC, for development) and
// plat_xenon.c (an Xbox 360 system plugin).
#ifndef LINK_PLAT_H
#define LINK_PLAT_H
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

void *plat_alloc(size_t bytes); // Zeroed. NULL when out of memory.
void plat_free(void *block);
uint64_t plat_ms(void);         // Monotonic milliseconds.
int64_t plat_unix_time(void);   // Seconds since 1970, UTC.
void plat_random(void *out, size_t bytes);
void plat_log(const char *format, ...);
int plat_format(char *out, size_t size, const char *format, ...);
void plat_sleep(uint32_t ms);

// TCP, blocking with time limits. A handle below zero is none.
int plat_tcp_connect(const char *host, uint16_t port, uint32_t timeout_ms);
int plat_tcp_send(int handle, const void *data, int bytes);              // All of it, or below zero.
int plat_tcp_receive(int handle, void *data, int bytes, uint32_t wait_ms); // Bytes, 0 on timeout, below zero when closed.
void plat_tcp_close(int handle);

typedef struct plat_mutex plat_mutex;
plat_mutex *plat_mutex_new(void);
void plat_lock(plat_mutex *mutex);
void plat_unlock(plat_mutex *mutex);
int plat_thread(void (*run)(void *), void *context); // 0 when started.
// The same for a thread that never runs the peer connection code: it gets a smaller stack on the console.
int plat_thread_light(void (*run)(void *), void *context);

// A whole file into a block from plat_alloc, with a zero byte after it. NULL when it can't be read.
char *plat_read_file(const char *path, size_t *bytes);
#endif
