// The POSIX and C library calls libjuice makes, on the console: XAM sockets as a system caller, kernel threads,
// the plugin's allocator. Only what libjuice uses, and only IPv4.
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

#include "xsdk/kernel.h"

#include "juice/juice.h"
#include "plat.h"

#include "ctype_table.h"

int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_size, char *service,
	socklen_t service_size, int flags);
uint32_t plat_xenon_resolve(const char *host);
uint32_t plat_xenon_block_bytes(const void *block);
void link_exit(int code);

enum { CALLER_SYSTEM = 2, OPTION_INSECURE = 0x5801, FIONBIO_ = 0x8004667E, POLL_LIMIT_MS = 50 };

// --- errno ---

static int last_error;

int *__errno(void)
{
	return &last_error;
}

static int failed(void)
{
	switch (NetDll_WSAGetLastError()) {
	case 10004: last_error = EINTR; break;
	case 10013: last_error = EACCES; break;
	case 10035: last_error = EAGAIN; break;
	case 10036: last_error = EINPROGRESS; break;
	case 10040: last_error = EMSGSIZE; break;
	case 10048: last_error = EADDRINUSE; break;
	case 10051: last_error = ENETUNREACH; break;
	case 10052: last_error = ENETRESET; break;
	case 10054: last_error = ECONNRESET; break;
	case 10061: last_error = ECONNREFUSED; break;
	default: last_error = EIO; break;
	}
	return -1;
}

// --- memory ---

void *malloc(size_t bytes)
{
	return plat_alloc(bytes);
}

void *calloc(size_t count, size_t size)
{
	return size && count > (size_t)-1 / size ? NULL : plat_alloc(count * size);
}

void free(void *block)
{
	plat_free(block);
}

void *realloc(void *block, size_t bytes)
{
	if (!block)
		return plat_alloc(bytes);
	const uint32_t old = plat_xenon_block_bytes(block);
	void *grown = plat_alloc(bytes);
	if (!grown)
		return NULL;
	memcpy(grown, block, old < bytes ? old : bytes);
	plat_free(block);
	return grown;
}

// --- text ---

int vsnprintf(char *out, size_t size, const char *format, va_list arguments)
{
	if (!size)
		return 0;
	const int32_t length = _vsnprintf(out, (uint32_t)size, format, arguments);
	if (length < 0 || (size_t)length >= size) {
		out[size - 1] = 0;
		// The length it would have had is unknown; "didn't fit" is what callers test for.
		return (int)size;
	}
	return length;
}

int snprintf(char *out, size_t size, const char *format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	const int length = vsnprintf(out, size, format, arguments);
	va_end(arguments);
	return length;
}

// %Ns, %d and %u, literal text, and spaces that match any run of spaces: what libjuice's SDP reader uses.
int sscanf(const char *text, const char *format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	int stored = 0;
	for (; *format; format++) {
		if (*format == ' ') {
			while (*text == ' ' || *text == '\t')
				text++;
			continue;
		}
		if (*format != '%') {
			if (*text != *format)
				break;
			text++;
			continue;
		}
		format++;
		size_t width = 0;
		for (; *format >= '0' && *format <= '9'; format++)
			width = width * 10 + (size_t)(*format - '0');
		while (*text == ' ' || *text == '\t')
			text++;
		if (!*text)
			break;
		if (*format == 's') {
			char *out = va_arg(arguments, char *);
			size_t length = 0;
			while (*text && *text != ' ' && *text != '\t' && *text != '\r' && *text != '\n' && (!width || length < width))
				out[length++] = *text++;
			out[length] = 0;
			stored++;
		} else if (*format == 'd' || *format == 'u') {
			const int negative = *text == '-';
			if (negative || *text == '+')
				text++;
			if (*text < '0' || *text > '9')
				break;
			uint32_t value = 0;
			for (; *text >= '0' && *text <= '9'; text++)
				value = value * 10 + (uint32_t)(*text - '0');
			*va_arg(arguments, uint32_t *) = negative ? (uint32_t)-(int32_t)value : value;
			stored++;
		} else {
			break;
		}
	}
	va_end(arguments);
	return stored;
}

void __assert_func(const char *file, int line, const char *function, const char *expression)
{
	plat_log("assert: %s:%d %s: %s", file, line, function ? function : "", expression);
	link_exit(1);
	for (;;) {
	}
}

// --- time and random ---

time_t time(time_t *out)
{
	const time_t now = (time_t)plat_unix_time();
	if (out)
		*out = now;
	return now;
}

int clock_gettime(clockid_t clock, struct timespec *out)
{
	(void)clock;
	const uint64_t ms = plat_ms();
	out->tv_sec = (time_t)(ms / 1000);
	out->tv_nsec = (long)(ms % 1000) * 1000000;
	return 0;
}

long random(void)
{
	uint32_t value;
	plat_random(&value, sizeof value);
	return (long)(value >> 1);
}

void srandom(unsigned seed)
{
	(void)seed;
}

// --- libjuice's log, in place of its log.c ---

static juice_log_level_t log_level = JUICE_LOG_LEVEL_WARN;
static juice_log_cb_t log_handler;

void juice_set_log_level(juice_log_level_t level)
{
	log_level = level;
}

void juice_set_log_handler(juice_log_cb_t handler)
{
	log_handler = handler;
}

bool juice_log_is_enabled(juice_log_level_t level)
{
	return level != JUICE_LOG_LEVEL_NONE && level >= log_level;
}

void juice_log_write(juice_log_level_t level, const char *file, int line, const char *format, ...)
{
	if (!juice_log_is_enabled(level))
		return;
	char text[300];
	const char *name = file;
	for (const char *at = file; *at; at++)
		if (*at == '/' || *at == '\\')
			name = at + 1;
	const int head = plat_format(text, sizeof text, "%s:%d: ", name, line);
	va_list arguments;
	va_start(arguments, format);
	(void)vsnprintf(text + (head > 0 ? head : 0), sizeof text - (size_t)(head > 0 ? head : 0), format, arguments);
	va_end(arguments);
	if (log_handler)
		log_handler(level, text);
	else
		plat_log("juice: %s", text);
}

// --- threads ---

int pthread_mutexattr_init(pthread_mutexattr_t *attributes)
{
	(void)attributes;
	return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *attributes, int type)
{
	(void)attributes;
	(void)type; // A critical section may be entered again by its owner, which covers both kinds.
	return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t *attributes)
{
	(void)attributes;
	return 0;
}

int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attributes)
{
	(void)attributes;
	RTL_CRITICAL_SECTION *section = plat_alloc(sizeof *section);
	if (!section)
		return ENOMEM;
	RtlInitializeCriticalSection(section);
	*mutex = (pthread_mutex_t)(uintptr_t)section;
	return 0;
}

// libjuice also has mutexes that start out as the initializer value and are never passed to pthread_mutex_init:
// those get their critical section at the first lock, whichever thread wins.
int pthread_mutex_lock(pthread_mutex_t *mutex)
{
	if (*mutex == (pthread_mutex_t)_PTHREAD_MUTEX_INITIALIZER) {
		RTL_CRITICAL_SECTION *section = plat_alloc(sizeof *section);
		if (!section)
			return ENOMEM;
		RtlInitializeCriticalSection(section);
		if (!__sync_bool_compare_and_swap(mutex, (pthread_mutex_t)_PTHREAD_MUTEX_INITIALIZER,
				(pthread_mutex_t)(uintptr_t)section))
			plat_free(section);
	}
	RtlEnterCriticalSection((RTL_CRITICAL_SECTION *)(uintptr_t)*mutex);
	return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
	RtlLeaveCriticalSection((RTL_CRITICAL_SECTION *)(uintptr_t)*mutex);
	return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
	if (*mutex != (pthread_mutex_t)_PTHREAD_MUTEX_INITIALIZER)
		plat_free((void *)(uintptr_t)*mutex);
	*mutex = 0;
	return 0;
}

typedef struct {
	void *(*run)(void *);
	void *argument;
} thread_start;

static volatile uint32_t juice_threads;

uint32_t juice_shim_threads(void)
{
	return juice_threads;
}

static uint32_t thread_entry(void *parameter)
{
	const thread_start start = *(thread_start *)parameter;
	plat_free(parameter);
	(void)start.run(start.argument);
	__sync_fetch_and_sub(&juice_threads, 1);
	return 0;
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *argument)
{
	(void)attributes;
	thread_start *start = plat_alloc(sizeof *start);
	if (!start)
		return ENOMEM;
	*start = (thread_start){ run, argument };
	HANDLE handle = 0;
	uint32_t id = 0;
	__sync_fetch_and_add(&juice_threads, 1);
	if (!NT_SUCCESS(ExCreateThread(&handle, 128 * 1024, &id, NULL, (void *)thread_entry, start, 2 | 1u << (24 + 4)))) {
		__sync_fetch_and_sub(&juice_threads, 1);
		plat_free(start);
		return EAGAIN;
	}
	*thread = (pthread_t)handle;
	return 0;
}

int pthread_join(pthread_t thread, void **result)
{
	if (result)
		*result = NULL;
	(void)NtWaitForSingleObjectEx((HANDLE)thread, 0, 0, NULL);
	(void)NtClose((HANDLE)thread);
	return 0;
}

// --- sockets ---

int socket(int domain, int type, int protocol)
{
	if (domain != AF_INET) {
		last_error = EAFNOSUPPORT;
		return -1;
	}
	const int32_t handle = NetDll_socket(CALLER_SYSTEM, domain, type, protocol);
	if (handle < 0)
		return failed();
	const uint32_t on = 1;
	(void)NetDll_setsockopt(CALLER_SYSTEM, handle, SOL_SOCKET, OPTION_INSECURE, &on, sizeof on);
	return handle;
}

int close(int handle)
{
	return NetDll_closesocket(CALLER_SYSTEM, handle) ? failed() : 0;
}

int bind(int handle, const struct sockaddr *address, socklen_t length)
{
	return NetDll_bind(CALLER_SYSTEM, handle, address, (int32_t)length) ? failed() : 0;
}

int connect(int handle, const struct sockaddr *address, socklen_t length)
{
	return NetDll_connect(CALLER_SYSTEM, handle, address, (int32_t)length) ? failed() : 0;
}

ssize_t send(int handle, const void *data, size_t bytes, int flags)
{
	const int32_t sent = NetDll_send(CALLER_SYSTEM, handle, data, (int32_t)bytes, flags);
	return sent < 0 ? failed() : sent;
}

ssize_t recv(int handle, void *data, size_t bytes, int flags)
{
	const int32_t got = NetDll_recv(CALLER_SYSTEM, handle, data, (int32_t)bytes, flags);
	return got < 0 ? failed() : got;
}

ssize_t sendto(int handle, const void *data, size_t bytes, int flags, const struct sockaddr *to, socklen_t length)
{
	const int32_t sent = NetDll_sendto(CALLER_SYSTEM, handle, data, (int32_t)bytes, flags, to, (int32_t)length);
	return sent < 0 ? failed() : sent;
}

ssize_t recvfrom(int handle, void *data, size_t bytes, int flags, struct sockaddr *from, socklen_t *length)
{
	int32_t from_length = length ? (int32_t)*length : 0;
	const int32_t got =
		NetDll_recvfrom(CALLER_SYSTEM, handle, data, (int32_t)bytes, flags, from, length ? &from_length : NULL);
	if (got < 0)
		return failed();
	if (length)
		*length = (socklen_t)from_length;
	return got;
}

int getsockname(int handle, struct sockaddr *address, socklen_t *length)
{
	int32_t size = (int32_t)*length;
	if (NetDll_getsockname(CALLER_SYSTEM, handle, address, &size))
		return failed();
	*length = (socklen_t)size;
	return 0;
}

int setsockopt(int handle, int level, int name, const void *value, socklen_t length)
{
	// Only socket-level options exist here; the IP-level ones libjuice sets are hints. So are its 1 MiB buffers,
	// which the system's small share of memory can't spare.
	if (level != SOL_SOCKET || name == SO_RCVBUF || name == SO_SNDBUF)
		return 0;
	return NetDll_setsockopt(CALLER_SYSTEM, handle, level, name, value, (int32_t)length) ? failed() : 0;
}

int getsockopt(int handle, int level, int name, void *value, socklen_t *length)
{
	int32_t size = (int32_t)*length;
	if (NetDll_getsockopt(CALLER_SYSTEM, handle, level, name, value, &size))
		return failed();
	*length = (socklen_t)size;
	return 0;
}

int ioctl(int handle, unsigned long request, ...)
{
	va_list arguments;
	va_start(arguments, request);
	uint32_t *value = va_arg(arguments, uint32_t *);
	va_end(arguments);
	return NetDll_ioctlsocket(CALLER_SYSTEM, handle, (uint32_t)request, value) ? failed() : 0;
}

int fcntl(int handle, int command, ...)
{
	va_list arguments;
	va_start(arguments, command);
	const int flags = va_arg(arguments, int);
	va_end(arguments);
	if (command == F_SETFL) {
		uint32_t non_blocking = (flags & O_NONBLOCK) != 0;
		return NetDll_ioctlsocket(CALLER_SYSTEM, handle, FIONBIO_, &non_blocking) ? failed() : 0;
	}
	return 0;
}

// Never longer than POLL_LIMIT_MS: libjuice wakes its thread with a datagram to itself, which this stack may not
// deliver, and a timeout only makes it look at its timers.
int poll(struct pollfd *sockets, nfds_t count, int timeout_ms)
{
	WSA_FD_SET readable = { 0 }, writable = { 0 };
	for (nfds_t i = 0; i < count; i++) {
		sockets[i].revents = 0;
		if (sockets[i].fd < 0)
			continue;
		if (sockets[i].events & POLLIN && readable.count < WSA_FD_SET_SOCKETS)
			readable.sockets[readable.count++] = sockets[i].fd;
		if (sockets[i].events & POLLOUT && writable.count < WSA_FD_SET_SOCKETS)
			writable.sockets[writable.count++] = sockets[i].fd;
	}
	if (timeout_ms < 0 || timeout_ms > POLL_LIMIT_MS)
		timeout_ms = POLL_LIMIT_MS;
	if (!readable.count && !writable.count) {
		plat_sleep((uint32_t)timeout_ms);
		return 0;
	}
	const WSA_TIMEVAL limit = { timeout_ms / 1000, timeout_ms % 1000 * 1000 };
	const int32_t ready = NetDll_select(CALLER_SYSTEM, 0, readable.count ? &readable : NULL,
		writable.count ? &writable : NULL, NULL, &limit);
	if (ready < 0)
		return failed();
	int marked = 0;
	for (nfds_t i = 0; i < count; i++) {
		for (uint32_t k = 0; k < readable.count; k++)
			if (readable.sockets[k] == sockets[i].fd && sockets[i].events & POLLIN)
				sockets[i].revents |= POLLIN;
		for (uint32_t k = 0; k < writable.count; k++)
			if (writable.sockets[k] == sockets[i].fd && sockets[i].events & POLLOUT)
				sockets[i].revents |= POLLOUT;
		marked += sockets[i].revents != 0;
	}
	return marked;
}

// libjuice's other connection modes name these; the one in use (one port for every peer) never calls them.
int pipe(int handles[2])
{
	(void)handles;
	last_error = ENOSYS;
	return -1;
}

ssize_t read(int handle, void *data, size_t bytes)
{
	(void)handle;
	(void)data;
	(void)bytes;
	last_error = ENOSYS;
	return -1;
}

ssize_t write(int handle, const void *data, size_t bytes)
{
	(void)handle;
	(void)data;
	(void)bytes;
	last_error = ENOSYS;
	return -1;
}

// --- names and addresses ---

typedef struct {
	struct addrinfo info;
	struct sockaddr_in address;
} resolved;

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **result)
{
	if (hints && hints->ai_family != AF_UNSPEC && hints->ai_family != AF_INET)
		return EAI_FAMILY;
	uint32_t port = 0;
	for (const char *at = service ? service : ""; *at; at++) {
		if (*at < '0' || *at > '9')
			return EAI_SERVICE;
		port = port * 10 + (uint32_t)(*at - '0');
	}
	uint32_t address = 0;
	if (node && *node) {
		// No IPv6, and no lookup when the caller said the text is an address already.
		int numeric = 1;
		for (const char *at = node; *at; at++)
			if (*at == ':')
				return EAI_NONAME;
			else if (*at != '.' && (*at < '0' || *at > '9'))
				numeric = 0;
		if (!numeric && hints && hints->ai_flags & AI_NUMERICHOST)
			return EAI_NONAME;
		address = plat_xenon_resolve(node);
		if (!address)
			return EAI_NONAME;
	} else if (!hints || !(hints->ai_flags & AI_PASSIVE)) {
		address = INADDR_LOOPBACK;
	}
	resolved *out = plat_alloc(sizeof *out);
	if (!out)
		return EAI_MEMORY;
	out->address.sin_family = AF_INET;
	out->address.sin_port = (in_port_t)port;
	out->address.sin_addr.s_addr = address;
	out->info.ai_family = AF_INET;
	out->info.ai_socktype = hints && hints->ai_socktype ? hints->ai_socktype : SOCK_DGRAM;
	out->info.ai_protocol = hints && hints->ai_protocol ? hints->ai_protocol
		: out->info.ai_socktype == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP;
	out->info.ai_addrlen = sizeof out->address;
	out->info.ai_addr = (struct sockaddr *)&out->address;
	*result = &out->info;
	return 0;
}

void freeaddrinfo(struct addrinfo *list)
{
	plat_free(list); // The one entry is the head of its block.
}

int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_size, char *service,
	socklen_t service_size, int flags)
{
	(void)flags;
	if (address->sa_family != AF_INET || length < sizeof(struct sockaddr_in))
		return EAI_FAMILY;
	const struct sockaddr_in *in = (const struct sockaddr_in *)address;
	const uint32_t value = in->sin_addr.s_addr;
	if (host && plat_format(host, host_size, "%u.%u.%u.%u", (unsigned)(value >> 24), (unsigned)(value >> 16 & 255),
						(unsigned)(value >> 8 & 255), (unsigned)(value & 255)) < 0)
		return EAI_FAIL;
	if (service && plat_format(service, service_size, "%u", (unsigned)in->sin_port) < 0)
		return EAI_FAIL;
	return 0;
}

typedef struct {
	struct ifaddrs entry;
	struct sockaddr_in address;
	char name[8];
} interface;

int getifaddrs(struct ifaddrs **list)
{
	XNADDR own;
	memset(&own, 0, sizeof own);
	(void)NetDll_XNetGetTitleXnAddr(CALLER_SYSTEM, &own);
	interface *out = plat_alloc(sizeof *out);
	if (!out) {
		last_error = ENOMEM;
		return -1;
	}
	strcpy(out->name, "eth0");
	out->address.sin_family = AF_INET;
	out->address.sin_addr.s_addr = own.address;
	out->entry.ifa_name = out->name;
	out->entry.ifa_flags = own.address ? IFF_UP | IFF_RUNNING : 0;
	out->entry.ifa_addr = (struct sockaddr *)&out->address;
	*list = &out->entry;
	return 0;
}

void freeifaddrs(struct ifaddrs *list)
{
	plat_free(list);
}
