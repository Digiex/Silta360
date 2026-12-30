// The console backend: an Xbox 360 system plugin built with xsdk. Kernel and XAM calls only; no C library.
#include "plat.h"

#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/plugin.h"

enum {
	CALLER_SYSTEM = 2,
	AF_INET_ = 2,
	SOCK_STREAM_ = 1,
	SOCK_DGRAM_ = 2,
	PROTO_TCP = 6,
	PROTO_UDP = 17,
	SOL_SOCKET_ = 0xFFFF,
	OPTION_INSECURE = 0x5801,
	TCP_NODELAY_ = 1,
	DNS_PENDING = 10036,
	ARENA_ALIGN = 16,
	// Every stack comes out of the system's own small share of memory. The deepest use seen was 10 KB on a relay
	// thread; the peer connection code has frames of up to 15 KB and gets the larger one.
	THREAD_STACK = 64 * 1024,
	THREAD_STACK_LIGHT = 32 * 1024,
	ARENA_STEP = 64 * 1024, // Memory is taken and given back in pieces of this size.
	ARENA_SPARE = 2 * ARENA_STEP, // Free memory at the end beyond this goes back to the system.
	MEM_COMMIT_ = 0x1000,
	MEM_RESERVE_ = 0x2000,
	MEM_DECOMMIT_ = 0x4000,
	MEM_RELEASE_ = 0x8000,
	PAGE_READWRITE_ = 4,
	// A system thread on hardware thread 4, away from the title's main threads.
	THREAD_FLAGS = 2 | 1u << (24 + 4),
};

typedef struct {
	uint16_t family;
	uint16_t port;
	uint32_t address;
	uint8_t zero[8];
} ADDRESS;

// --- memory: one range of addresses kept at start and filled in as it is used; first fit, neighbours merged on
// free ---

typedef struct block {
	uint32_t bytes; // Of the whole block, header included; the low bit says it is in use.
	uint32_t before; // Bytes of the block before this one, 0 for the first.
} block;

static struct {
	uint8_t *base;
	uint32_t bytes; // In use by blocks: the part of the range that has memory behind it.
	uint32_t most; // The whole range.
	uint32_t used, peak, failed;
	RTL_CRITICAL_SECTION section;
} arena;

static RTL_CRITICAL_SECTION log_section;
static int32_t log_socket = -1;
static ADDRESS log_to;
static volatile int clock_set;
static uint64_t clock_base_ms;
static int64_t clock_base_seconds;
static volatile int log_to_file = 1;

// The file is opened for every line, too slow for debug output; this leaves only the network copy.
void plat_xenon_log_file(int on)
{
	log_to_file = on;
}

void plat_xenon_release(void);

// Puts memory behind more of the range, enough for a block of `need` bytes at the end. In the arena's section.
static int arena_grow(uint32_t last, uint32_t need)
{
	block *tail = arena.bytes ? (block *)(arena.base + last) : NULL;
	const uint32_t have = tail && !(tail->bytes & 1) ? tail->bytes : 0;
	const uint32_t more = (need - have + ARENA_STEP - 1) & ~(uint32_t)(ARENA_STEP - 1);
	if (more > arena.most - arena.bytes)
		return -1;
	void *at = arena.base + arena.bytes;
	uint32_t bytes = more;
	if (!NT_SUCCESS(NtAllocateVirtualMemory(&at, &bytes, MEM_COMMIT_, PAGE_READWRITE_, 0)))
		return -1;
	if (have)
		tail->bytes += more;
	else
		*(block *)(arena.base + arena.bytes) = (block){ more, tail ? tail->bytes & ~1u : 0 };
	arena.bytes += more;
	return 0;
}

// Gives the end of the range back when the last block is free and long. In the arena's section.
static void arena_trim(uint32_t at, block *tail)
{
	const uint32_t keep = (at + sizeof(block) + ARENA_STEP - 1) & ~(uint32_t)(ARENA_STEP - 1);
	if (arena.bytes < keep + ARENA_SPARE)
		return;
	void *from = arena.base + keep + ARENA_STEP;
	uint32_t bytes = arena.bytes - keep - ARENA_STEP;
	if (!NT_SUCCESS(NtFreeVirtualMemory(&from, &bytes, MEM_DECOMMIT_, 0)))
		return;
	arena.bytes = keep + ARENA_STEP;
	tail->bytes = arena.bytes - at;
}

int plat_xenon_start(uint32_t arena_bytes, uint32_t log_address, uint16_t log_port)
{
	RtlInitializeCriticalSection(&arena.section);
	RtlInitializeCriticalSection(&log_section);
	// Only addresses are kept here, so this costs the system's small share of memory nothing yet.
	void *base = NULL;
	uint32_t bytes = 0;
	for (uint32_t want = arena_bytes; want >= arena_bytes / 4 && !base; want /= 2) {
		bytes = want;
		if (!NT_SUCCESS(NtAllocateVirtualMemory(&base, &bytes, MEM_RESERVE_, PAGE_READWRITE_, 0)))
			base = NULL;
	}
	if (!base)
		return -1;
	arena.base = base;
	arena.most = bytes & ~(uint32_t)(ARENA_STEP - 1);
	arena.bytes = 0;
	RtlEnterCriticalSection(&arena.section);
	const int grown = arena_grow(0, ARENA_STEP);
	RtlLeaveCriticalSection(&arena.section);
	if (grown) {
		plat_xenon_release();
		return -1;
	}
	if (log_address)
		log_to = (ADDRESS){ AF_INET_, log_port, log_address, { 0 } };
	return 0;
}

// Opens the socket log lines go out on, once the network is up. Nothing without a log address.
void plat_xenon_log_socket(void)
{
	if (!log_to.address || log_socket >= 0)
		return;
	const int32_t handle = NetDll_socket(CALLER_SYSTEM, AF_INET_, SOCK_DGRAM_, PROTO_UDP);
	const uint32_t on = 1;
	if (handle >= 0) {
		(void)NetDll_setsockopt(CALLER_SYSTEM, handle, SOL_SOCKET_, OPTION_INSECURE, &on, sizeof on);
		log_socket = handle;
	}
}

void plat_xenon_stop(void)
{
	const int32_t handle = log_socket;
	log_socket = -1;
	if (handle >= 0)
		(void)NetDll_closesocket(CALLER_SYSTEM, handle);
}

// Gives the region back. Only once every thread that used it has ended.
void plat_xenon_release(void)
{
	void *base = arena.base;
	uint32_t bytes = 0;
	arena.base = NULL;
	if (base)
		(void)NtFreeVirtualMemory(&base, &bytes, MEM_RELEASE_, 0);
}

void plat_xenon_memory(uint32_t *base, uint32_t *bytes, uint32_t *used, uint32_t *peak, uint32_t *failed)
{
	*base = (uint32_t)(uintptr_t)arena.base;
	*bytes = arena.bytes;
	*used = arena.used;
	*peak = arena.peak;
	*failed = arena.failed;
}

// From then on the time counts from here on the processor's own counter: the console's clock may be wrong, and
// early in a start it is not set yet and jumps later.
void plat_xenon_set_time(int64_t unix_seconds)
{
	clock_set = 0;
	clock_base_ms = plat_ms();
	clock_base_seconds = unix_seconds;
	clock_set = 1;
}

void *plat_alloc(size_t bytes)
{
	if (!arena.base || bytes > 0x40000000u)
		return NULL;
	const uint32_t need = ((uint32_t)bytes + sizeof(block) + ARENA_ALIGN - 1) & ~(uint32_t)(ARENA_ALIGN - 1);
	void *found = NULL;
	RtlEnterCriticalSection(&arena.section);
	uint32_t last = 0;
	int grown = 0;
	for (uint32_t at = 0;;) {
		if (at >= arena.bytes) {
			// Nothing free is long enough: once, take more memory and look again from the last block.
			if (grown || arena_grow(last, need))
				break;
			grown = 1;
			at = last;
			continue;
		}
		block *b = (block *)(arena.base + at);
		const uint32_t size = b->bytes & ~1u;
		last = at;
		if (!(b->bytes & 1) && size >= need) {
			if (size - need >= 2 * ARENA_ALIGN) {
				block *rest = (block *)(arena.base + at + need);
				*rest = (block){ size - need, need };
				if (at + size < arena.bytes)
					((block *)(arena.base + at + size))->before = size - need;
				b->bytes = need;
			}
			b->bytes |= 1;
			arena.used += b->bytes & ~1u;
			if (arena.used > arena.peak)
				arena.peak = arena.used;
			found = b + 1;
			break;
		}
		at += size;
	}
	if (!found)
		arena.failed++;
	RtlLeaveCriticalSection(&arena.section);
	if (found)
		memset(found, 0, need - sizeof(block));
	return found;
}

// How many bytes the caller of plat_alloc may use in this block.
uint32_t plat_xenon_block_bytes(const void *pointer)
{
	return (((const block *)pointer - 1)->bytes & ~1u) - sizeof(block);
}

void plat_free(void *pointer)
{
	if (!pointer)
		return;
	RtlEnterCriticalSection(&arena.section);
	block *b = (block *)pointer - 1;
	uint32_t at = (uint32_t)((uint8_t *)b - arena.base);
	uint32_t size = b->bytes & ~1u;
	arena.used -= size;
	if (at + size < arena.bytes) {
		block *next = (block *)(arena.base + at + size);
		if (!(next->bytes & 1))
			size += next->bytes;
	}
	if (b->before) {
		block *previous = (block *)(arena.base + at - b->before);
		if (!(previous->bytes & 1)) {
			size += previous->bytes;
			at -= b->before;
			b = previous;
		}
	}
	b->bytes = size;
	if (at + size < arena.bytes)
		((block *)(arena.base + at + size))->before = size;
	else
		arena_trim(at, b);
	RtlLeaveCriticalSection(&arena.section);
}

// --- time, random, log ---

// Since the console started, from the processor's time base, which no clock change moves.
uint64_t plat_ms(void)
{
	static uint32_t per_ms;
	if (!per_ms)
		per_ms = (uint32_t)(KeQueryPerformanceFrequency() / 1000);
	return __builtin_ppc_get_timebase() / per_ms;
}

int64_t plat_unix_time(void)
{
	if (clock_set)
		return clock_base_seconds + (int64_t)((plat_ms() - clock_base_ms) / 1000);
	uint64_t now = 0;
	KeQuerySystemTime(&now);
	return (int64_t)(now / 10000000u) - 11644473600ll;
}

void plat_random(void *out, size_t bytes)
{
	XeCryptRandom(out, (uint32_t)bytes);
}

void plat_log(const char *format, ...)
{
	char line[400];
	va_list arguments;
	va_start(arguments, format);
	int32_t length = _vsnprintf(line, sizeof line - 1, format, arguments);
	va_end(arguments);
	if (length < 0 || length > (int32_t)sizeof line - 1)
		length = sizeof line - 1;
	line[length] = 0;
	RtlEnterCriticalSection(&log_section);
	if (log_to_file)
		xsdk_plugin_log("%s", line);
	if (log_socket >= 0)
		(void)NetDll_sendto(CALLER_SYSTEM, log_socket, line, length, 0, &log_to, sizeof log_to);
	RtlLeaveCriticalSection(&log_section);
}

int plat_format(char *out, size_t size, const char *format, ...)
{
	if (!size)
		return -1;
	va_list arguments;
	va_start(arguments, format);
	const int32_t length = _vsnprintf(out, (uint32_t)size, format, arguments);
	va_end(arguments);
	if (length < 0 || (size_t)length >= size) {
		out[size - 1] = 0;
		return -1;
	}
	return length;
}

void plat_sleep(uint32_t ms)
{
	const int64_t interval = -(int64_t)ms * 10000;
	(void)KeDelayExecutionThread(0, 0, &interval);
}

// --- TCP ---

uint32_t plat_xenon_resolve(const char *host)
{
	// Dotted numbers need no lookup.
	uint32_t address = 0, part = 0, parts = 0, digits = 0;
	const char *at = host;
	for (;; at++) {
		if (*at >= '0' && *at <= '9') {
			part = part * 10 + (uint32_t)(*at - '0');
			digits++;
		} else if ((*at == '.' || !*at) && digits && part < 256) {
			address = address << 8 | part;
			part = digits = 0;
			parts++;
			if (!*at)
				break;
		} else {
			parts = 0;
			break;
		}
	}
	if (parts == 4)
		return address;
	XNDNS *result = NULL;
	address = 0;
	if (NetDll_XNetDnsLookup(CALLER_SYSTEM, host, 0, &result) != 0 || !result)
		return 0;
	for (uint32_t waited = 0; result->status == DNS_PENDING && waited < 8000; waited += 50)
		plat_sleep(50);
	if (result->status == 0 && result->count)
		address = result->addresses[0];
	(void)NetDll_XNetDnsRelease(CALLER_SYSTEM, result);
	return address;
}

// The time from an SNTP server, kept as an offset to the console's clock, which the room's messages need to be
// within a minute of real time. 0 when it was set.
int plat_xenon_sntp(const char *host, uint32_t timeout_ms)
{
	enum { NTP_PORT = 123, PACKET_BYTES = 48, TRANSMIT_SECONDS = 40 };
	const uint32_t address = plat_xenon_resolve(host);
	if (!address)
		return -1;
	const int32_t handle = NetDll_socket(CALLER_SYSTEM, AF_INET_, SOCK_DGRAM_, PROTO_UDP);
	if (handle < 0)
		return -1;
	const uint32_t on = 1;
	(void)NetDll_setsockopt(CALLER_SYSTEM, handle, SOL_SOCKET_, OPTION_INSECURE, &on, sizeof on);
	const ADDRESS to = { AF_INET_, NTP_PORT, address, { 0 } };
	uint8_t packet[PACKET_BYTES] = { 0x1B }; // version 3, client
	int result = -1;
	if (NetDll_sendto(CALLER_SYSTEM, handle, packet, sizeof packet, 0, &to, sizeof to) == (int32_t)sizeof packet) {
		WSA_FD_SET readable = { 1, { handle } };
		const WSA_TIMEVAL limit = { (int32_t)(timeout_ms / 1000), (int32_t)(timeout_ms % 1000) * 1000 };
		if (NetDll_select(CALLER_SYSTEM, 0, &readable, NULL, NULL, &limit) > 0 &&
			NetDll_recvfrom(CALLER_SYSTEM, handle, packet, sizeof packet, 0, NULL, NULL) == (int32_t)sizeof packet) {
			const uint32_t seconds = (uint32_t)packet[TRANSMIT_SECONDS] << 24 | (uint32_t)packet[TRANSMIT_SECONDS + 1] << 16 |
				(uint32_t)packet[TRANSMIT_SECONDS + 2] << 8 | packet[TRANSMIT_SECONDS + 3];
			// Seconds since 1900; a zero answer is a server that doesn't know the time.
			if (seconds > 2208988800u) {
				plat_xenon_set_time((int64_t)seconds - 2208988800ll);
				result = 0;
			}
		}
	}
	(void)NetDll_closesocket(CALLER_SYSTEM, handle);
	return result;
}

// --- Files, whole ---

static NTSTATUS open_file(const char *path, uint32_t access, uint32_t disposition, HANDLE *file)
{
	uint16_t bytes = 0;
	while (path[bytes])
		bytes++;
	const ANSI_STRING name = { .length = bytes, .maximum_length = (uint16_t)(bytes + 1), .pointer = path };
	const OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io_status;
	return NtCreateFile(file, access | SYNCHRONIZE, &attributes, &io_status, NULL, FILE_ATTRIBUTE_NORMAL,
		FILE_SHARE_READ, disposition, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
}

// The bytes read, fewer than max, with a 0 after them; -1 without the file.
int32_t plat_xenon_read_file(const char *path, char *out, uint32_t max)
{
	HANDLE file;
	if (!max || !NT_SUCCESS(open_file(path, GENERIC_READ, FILE_OPEN, &file)))
		return -1;
	IO_STATUS_BLOCK io_status = { 0 };
	const uint64_t start = 0;
	const NTSTATUS status = NtReadFile(file, 0, NULL, NULL, &io_status, out, max - 1, &start);
	(void)NtClose(file);
	if (!NT_SUCCESS(status) || io_status.information >= max)
		return -1;
	out[io_status.information] = 0;
	return (int32_t)io_status.information;
}

int32_t plat_xenon_write_file(const char *path, const char *data, uint32_t bytes)
{
	HANDLE file;
	if (!NT_SUCCESS(open_file(path, GENERIC_WRITE, FILE_OVERWRITE_IF, &file)))
		return -1;
	IO_STATUS_BLOCK io_status = { 0 };
	const uint64_t start = 0;
	const NTSTATUS status = NtWriteFile(file, 0, NULL, NULL, &io_status, data, bytes, &start);
	(void)NtClose(file);
	return NT_SUCCESS(status) ? 0 : -1;
}

int plat_tcp_connect(const char *host, uint16_t port, uint32_t timeout_ms)
{
	(void)timeout_ms; // The stack's own limit applies.
	const uint32_t address = plat_xenon_resolve(host);
	if (!address)
		return -1;
	const int32_t handle = NetDll_socket(CALLER_SYSTEM, AF_INET_, SOCK_STREAM_, PROTO_TCP);
	if (handle < 0)
		return -1;
	const uint32_t on = 1;
	(void)NetDll_setsockopt(CALLER_SYSTEM, handle, SOL_SOCKET_, OPTION_INSECURE, &on, sizeof on);
	const ADDRESS to = { AF_INET_, port, address, { 0 } };
	if (NetDll_connect(CALLER_SYSTEM, handle, &to, sizeof to) != 0) {
		(void)NetDll_closesocket(CALLER_SYSTEM, handle);
		return -1;
	}
	(void)NetDll_setsockopt(CALLER_SYSTEM, handle, PROTO_TCP, TCP_NODELAY_, &on, sizeof on);
	return handle;
}

int plat_tcp_send(int handle, const void *data, int bytes)
{
	const char *at = data;
	int left = bytes;
	while (left) {
		const int32_t sent = NetDll_send(CALLER_SYSTEM, handle, at, left, 0);
		if (sent <= 0)
			return -1;
		at += sent;
		left -= sent;
	}
	return bytes;
}

int plat_tcp_receive(int handle, void *data, int bytes, uint32_t wait_ms)
{
	WSA_FD_SET readable = { 1, { handle } };
	const WSA_TIMEVAL limit = { (int32_t)(wait_ms / 1000), (int32_t)(wait_ms % 1000) * 1000 };
	const int32_t ready = NetDll_select(CALLER_SYSTEM, 0, &readable, NULL, NULL, &limit);
	if (ready == 0)
		return 0;
	if (ready < 0)
		return -1;
	const int32_t got = NetDll_recv(CALLER_SYSTEM, handle, data, bytes, 0);
	return got > 0 ? got : -1;
}

void plat_tcp_close(int handle)
{
	(void)NetDll_closesocket(CALLER_SYSTEM, handle);
}

// --- threads ---

struct plat_mutex {
	RTL_CRITICAL_SECTION section;
};

plat_mutex *plat_mutex_new(void)
{
	plat_mutex *mutex = plat_alloc(sizeof *mutex);
	if (mutex)
		RtlInitializeCriticalSection(&mutex->section);
	return mutex;
}

void plat_lock(plat_mutex *mutex)
{
	RtlEnterCriticalSection(&mutex->section);
}

void plat_unlock(plat_mutex *mutex)
{
	RtlLeaveCriticalSection(&mutex->section);
}

typedef struct {
	void (*run)(void *);
	void *context;
} thread_start;

static volatile uint32_t threads_running;

static uint32_t thread_entry(void *parameter)
{
	const thread_start start = *(thread_start *)parameter;
	plat_free(parameter);
	start.run(start.context);
	__sync_fetch_and_sub(&threads_running, 1);
	return 0;
}

uint32_t plat_xenon_threads(void)
{
	return threads_running;
}

static int thread_start_with(void (*run)(void *), void *context, uint32_t stack)
{
	thread_start *start = plat_alloc(sizeof *start);
	if (!start)
		return -1;
	*start = (thread_start){ run, context };
	HANDLE thread = 0;
	uint32_t id = 0;
	__sync_fetch_and_add(&threads_running, 1);
	if (!NT_SUCCESS(ExCreateThread(&thread, stack, &id, NULL, (void *)thread_entry, start, THREAD_FLAGS))) {
		__sync_fetch_and_sub(&threads_running, 1);
		plat_free(start);
		return -1;
	}
	(void)NtClose(thread);
	return 0;
}

int plat_thread(void (*run)(void *), void *context)
{
	return thread_start_with(run, context, THREAD_STACK);
}

int plat_thread_light(void (*run)(void *), void *context)
{
	return thread_start_with(run, context, THREAD_STACK_LIGHT);
}

char *plat_read_file(const char *path, size_t *bytes)
{
	(void)path;
	(void)bytes;
	return NULL; // Nothing on the console reads files yet; the roots are built in.
}

// --- what Mbed TLS and secp256k1 ask of a C library ---

void *link_malloc(size_t bytes)
{
	return plat_alloc(bytes);
}

long long link_time(long long *out)
{
	const long long now = plat_unix_time();
	if (out)
		*out = now;
	return now;
}

long long mbedtls_ms_time(void)
{
	return (long long)plat_ms();
}

int link_snprintf(char *out, size_t size, const char *format, ...)
{
	if (!size)
		return -1;
	va_list arguments;
	va_start(arguments, format);
	const int32_t length = _vsnprintf(out, (uint32_t)size, format, arguments);
	va_end(arguments);
	if (length < 0 || (size_t)length >= size) {
		out[size - 1] = 0;
		return -1;
	}
	return length;
}

int link_vsnprintf(char *out, size_t size, const char *format, va_list arguments)
{
	if (!size)
		return -1;
	const int32_t length = _vsnprintf(out, (uint32_t)size, format, arguments);
	if (length < 0 || (size_t)length >= size) {
		out[size - 1] = 0;
		return -1;
	}
	return length;
}

int link_printf(const char *format, ...)
{
	(void)format;
	return 0;
}

void link_exit(int code)
{
	plat_log("plat: a library gave up, code %d; this thread sleeps for good", code);
	for (;;)
		plat_sleep(60000);
}

#include <time.h>
// Days to a date, for certificate validity (Howard Hinnant's civil_from_days).
struct tm *mbedtls_platform_gmtime_r(const long long *seconds, struct tm *out)
{
	long long days = *seconds / 86400, left = *seconds % 86400;
	if (left < 0) {
		left += 86400;
		days--;
	}
	days += 719468;
	const long long era = (days >= 0 ? days : days - 146096) / 146097;
	const unsigned day_of_era = (unsigned)(days - era * 146097);
	const unsigned year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
	const unsigned day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
	const unsigned month_index = (5 * day_of_year + 2) / 153;
	const unsigned month = month_index < 10 ? month_index + 3 : month_index - 9;
	memset(out, 0, sizeof *out);
	out->tm_year = (int)(year_of_era + era * 400 + (month <= 2)) - 1900;
	out->tm_mon = (int)month - 1;
	out->tm_mday = (int)(day_of_year - (153 * month_index + 2) / 5 + 1);
	out->tm_hour = (int)(left / 3600);
	out->tm_min = (int)(left % 3600 / 60);
	out->tm_sec = (int)(left % 60);
	return out;
}
