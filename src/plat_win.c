// The PC backend, for development: Windows sockets and threads.
#include "plat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

struct plat_mutex {
	CRITICAL_SECTION section;
};

static CRITICAL_SECTION log_section;
static int started;
static FILE *log_file;

void plat_win_start(const char *log_path)
{
	WSADATA data;
	WSAStartup(MAKEWORD(2, 2), &data);
	InitializeCriticalSection(&log_section);
	log_file = log_path ? fopen(log_path, "a") : NULL;
	started = 1;
}

void *plat_alloc(size_t bytes)
{
	return calloc(1, bytes ? bytes : 1);
}

void plat_free(void *block)
{
	free(block);
}

uint64_t plat_ms(void)
{
	return GetTickCount64();
}

int64_t plat_unix_time(void)
{
	return (int64_t)time(NULL);
}

void plat_random(void *out, size_t bytes)
{
	BCryptGenRandom(NULL, out, (ULONG)bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}

void plat_log(const char *format, ...)
{
	char line[1024];
	va_list arguments;
	va_start(arguments, format);
	vsnprintf(line, sizeof line, format, arguments);
	va_end(arguments);
	SYSTEMTIME now;
	GetLocalTime(&now);
	if (started)
		EnterCriticalSection(&log_section);
	printf("%02u:%02u:%02u.%03u %s\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, line);
	fflush(stdout);
	if (log_file) {
		fprintf(log_file, "%02u:%02u:%02u.%03u %s\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, line);
		fflush(log_file);
	}
	if (started)
		LeaveCriticalSection(&log_section);
}

int plat_format(char *out, size_t size, const char *format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	const int length = vsnprintf(out, size, format, arguments);
	va_end(arguments);
	return length < 0 || (size_t)length >= size ? -1 : length;
}

void plat_sleep(uint32_t ms)
{
	Sleep(ms);
}

int plat_tcp_connect(const char *host, uint16_t port, uint32_t timeout_ms)
{
	struct addrinfo hints = { 0 }, *found = NULL;
	char service[8];
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(service, sizeof service, "%u", port);
	if (getaddrinfo(host, service, &hints, &found) || !found)
		return -1;
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	u_long non_blocking = 1;
	int connected = 0;
	if (s != INVALID_SOCKET) {
		ioctlsocket(s, FIONBIO, &non_blocking);
		connect(s, found->ai_addr, (int)found->ai_addrlen);
		fd_set writable, failed; // A refusal shows in the second only.
		struct timeval limit = { (long)(timeout_ms / 1000), (long)(timeout_ms % 1000) * 1000 };
		FD_ZERO(&writable);
		FD_SET(s, &writable);
		FD_ZERO(&failed);
		FD_SET(s, &failed);
		int error = 0, error_size = sizeof error;
		connected = select(0, NULL, &writable, &failed, &limit) == 1 && FD_ISSET(s, &writable) &&
			!getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &error_size) && !error;
		non_blocking = 0;
		ioctlsocket(s, FIONBIO, &non_blocking);
		const int no_delay = 1;
		setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&no_delay, sizeof no_delay);
	}
	freeaddrinfo(found);
	if (!connected) {
		if (s != INVALID_SOCKET)
			closesocket(s);
		return -1;
	}
	return (int)s;
}

int plat_tcp_send(int handle, const void *data, int bytes)
{
	const char *at = data;
	int left = bytes;
	while (left) {
		const int sent = send((SOCKET)handle, at, left, 0);
		if (sent <= 0)
			return -1;
		at += sent;
		left -= sent;
	}
	return bytes;
}

int plat_tcp_receive(int handle, void *data, int bytes, uint32_t wait_ms)
{
	fd_set readable;
	struct timeval limit = { (long)(wait_ms / 1000), (long)(wait_ms % 1000) * 1000 };
	FD_ZERO(&readable);
	FD_SET((SOCKET)handle, &readable);
	const int ready = select(0, &readable, NULL, NULL, &limit);
	if (ready == 0)
		return 0;
	if (ready < 0)
		return -1;
	const int got = recv((SOCKET)handle, data, bytes, 0);
	return got > 0 ? got : -1;
}

void plat_tcp_close(int handle)
{
	closesocket((SOCKET)handle);
}

plat_mutex *plat_mutex_new(void)
{
	plat_mutex *mutex = calloc(1, sizeof *mutex);
	if (mutex)
		InitializeCriticalSection(&mutex->section);
	return mutex;
}

void plat_lock(plat_mutex *mutex)
{
	EnterCriticalSection(&mutex->section);
}

void plat_unlock(plat_mutex *mutex)
{
	LeaveCriticalSection(&mutex->section);
}

typedef struct {
	void (*run)(void *);
	void *context;
} thread_start;

static DWORD WINAPI thread_entry(LPVOID parameter)
{
	thread_start start = *(thread_start *)parameter;
	free(parameter);
	start.run(start.context);
	return 0;
}

int plat_thread(void (*run)(void *), void *context)
{
	thread_start *start = malloc(sizeof *start);
	if (!start)
		return -1;
	*start = (thread_start){ run, context };
	HANDLE thread = CreateThread(NULL, 0, thread_entry, start, 0, NULL);
	if (!thread) {
		free(start);
		return -1;
	}
	CloseHandle(thread);
	return 0;
}

int plat_thread_light(void (*run)(void *), void *context)
{
	return plat_thread(run, context);
}

char *plat_read_file(const char *path, size_t *bytes)
{
	FILE *file = fopen(path, "rb");
	if (!file)
		return NULL;
	fseek(file, 0, SEEK_END);
	const long size = ftell(file);
	fseek(file, 0, SEEK_SET);
	char *text = size >= 0 ? calloc(1, (size_t)size + 1) : NULL;
	if (text && fread(text, 1, (size_t)size, file) != (size_t)size) {
		free(text);
		text = NULL;
	}
	fclose(file);
	if (text)
		*bytes = (size_t)size;
	return text;
}
