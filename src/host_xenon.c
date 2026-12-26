// See host.h.
//
// A game that hosts a System Link session asks the system for a new session key and registers it; then it waits,
// sending nothing, until a search reaches it. A game that joins registers the host's key and never makes one. So
// a registered key that was made here means: hosting. The three calls are functions of the system's network
// library, found by ordinal; watching them covers every game, whenever it starts.
//
// The handlers run on the game's threads, in the middle of its call: they touch only the memory below.
#include "host.h"

#include <string.h>

#include <xsdk/kernel.h>

#include "hook.h"
#include "plat.h"

enum {
	ORDINAL_CREATE_KEY = 0x36,
	ORDINAL_REGISTER_KEY = 0x37,
	ORDINAL_UNREGISTER_KEY = 0x38,
	// What the system's own session functions register and unregister a session's key with. A game that hosts
	// with XSessionCreate never calls the two above: the system makes the key (seen above) and registers it here.
	ORDINAL_SESSION_REGISTER_KEY = 0x7C,
	ORDINAL_SESSION_UNREGISTER_KEY = 0x7D,
	WATCHED = 5,
	NEEDED = 3, // The session pair is watched where the system has it.
	KEY_ID_BYTES = 8,
	KEYS = 8,
};

typedef int32_t (*create_call)(uint32_t caller, uint8_t *id, uint8_t *key);
typedef int32_t (*register_call)(uint32_t caller, const uint8_t *id, const uint8_t *key);
typedef int32_t (*unregister_call)(uint32_t caller, const uint8_t *id);

typedef int32_t (*session_register_call)(uint32_t caller, uint32_t type, const uint8_t *id, const uint8_t *key);
typedef int32_t (*session_unregister_call)(uint32_t caller, uint32_t type, const uint8_t *id);

static hook hooks[WATCHED];
static volatile int watching;
static volatile uint32_t lock;
static uint8_t made[KEYS][KEY_ID_BYTES], hosted[KEYS][KEY_ID_BYTES];
static uint8_t made_used[KEYS], hosted_used[KEYS];
static uint32_t made_next;
static volatile uint32_t hosting;
static volatile host_counts counts;

static void take(void)
{
	while (__sync_lock_test_and_set(&lock, 1))
		;
}

static void give(void)
{
	__sync_lock_release(&lock);
}

static int find(uint8_t ids[KEYS][KEY_ID_BYTES], const uint8_t *used, const uint8_t *id)
{
	for (int i = 0; i < KEYS; i++) {
		if (used[i] && !memcmp(ids[i], id, KEY_ID_BYTES))
			return i;
	}
	return -1;
}

static int32_t on_create(uint32_t caller, uint8_t *id, uint8_t *key)
{
	const int32_t result = ((create_call)(uintptr_t)hooks[0].bridge)(caller, id, key);
	if (result == 0 && id) {
		take();
		const uint32_t at = made_next++ % KEYS;
		memcpy(made[at], id, KEY_ID_BYTES);
		made_used[at] = 1;
		counts.made++;
		give();
	}
	return result;
}

// A key was registered: one this console made is a session it hosts.
static void registered(const uint8_t *id)
{
	take();
	counts.registered++;
	if (find(made, made_used, id) >= 0 && find(hosted, hosted_used, id) < 0) {
		for (int i = 0; i < KEYS; i++) {
			if (!hosted_used[i]) {
				memcpy(hosted[i], id, KEY_ID_BYTES);
				hosted_used[i] = 1;
				hosting++;
				break;
			}
		}
	}
	give();
}

static void unregistered(const uint8_t *id)
{
	take();
	counts.unregistered++;
	const int at = find(hosted, hosted_used, id);
	if (at >= 0) {
		hosted_used[at] = 0;
		hosting--;
	}
	give();
}

static int32_t on_register(uint32_t caller, const uint8_t *id, const uint8_t *key)
{
	const int32_t result = ((register_call)(uintptr_t)hooks[1].bridge)(caller, id, key);
	if (result == 0 && id)
		registered(id);
	return result;
}

static int32_t on_unregister(uint32_t caller, const uint8_t *id)
{
	if (id)
		unregistered(id);
	return ((unregister_call)(uintptr_t)hooks[2].bridge)(caller, id);
}

static int32_t on_session_register(uint32_t caller, uint32_t type, const uint8_t *id, const uint8_t *key)
{
	const int32_t result = ((session_register_call)(uintptr_t)hooks[3].bridge)(caller, type, id, key);
	if (result == 0 && id)
		registered(id);
	return result;
}

static int32_t on_session_unregister(uint32_t caller, uint32_t type, const uint8_t *id)
{
	if (id)
		unregistered(id);
	return ((session_unregister_call)(uintptr_t)hooks[4].bridge)(caller, type, id);
}

int host_watch_start(void)
{
	static const uint32_t ordinals[WATCHED] = { ORDINAL_CREATE_KEY, ORDINAL_REGISTER_KEY, ORDINAL_UNREGISTER_KEY,
		ORDINAL_SESSION_REGISTER_KEY, ORDINAL_SESSION_UNREGISTER_KEY };
	static void *const handlers[WATCHED] = { (void *)on_create, (void *)on_register, (void *)on_unregister,
		(void *)on_session_register, (void *)on_session_unregister };
	if (watching)
		return 0;
	HANDLE xam = 0;
	void *address[WATCHED] = { 0 };
	if (XexGetModuleHandle("xam.xex", &xam) != 0)
		return 1;
	for (int i = 0; i < WATCHED; i++) {
		if (!NT_SUCCESS(XexGetProcedureAddress(xam, ordinals[i], &address[i])) || !address[i]) {
			if (i < NEEDED)
				return 1;
			address[i] = NULL;
		}
	}
	// The session pair goes together or not at all: half of it would count sessions that never end.
	if (!address[3] || !address[4])
		address[3] = address[4] = NULL;
	for (int i = 0; i < WATCHED; i++) {
		if (!address[i]) {
			plat_log("host: call %02X is not there: sessions made with it are not seen", (unsigned)ordinals[i]);
			continue;
		}
		const int failed = hook_install(&hooks[i], (uint32_t)(uintptr_t)address[i], handlers[i],
			silta_hook_bridges + i * HOOK_BRIDGE_WORDS);
		if (failed) {
			const uint32_t *const code = (const uint32_t *)address[i];
			plat_log("host: call %02X at %08X not watched (%d), it begins %08X %08X %08X %08X", (unsigned)ordinals[i],
				(unsigned)(uintptr_t)address[i], failed, (unsigned)code[0], (unsigned)code[1], (unsigned)code[2],
				(unsigned)code[3]);
			if (i >= NEEDED) {
				// Not left half watched either.
				if (i == 4)
					(void)hook_remove(&hooks[3]);
				break;
			}
			while (i-- > 0)
				(void)hook_remove(&hooks[i]);
			return failed;
		}
	}
	watching = 1;
	return 0;
}

int host_watch_stop(void)
{
	int stuck = 0;
	for (int i = 0; i < WATCHED; i++)
		stuck |= hook_remove(&hooks[i]);
	if (!stuck)
		watching = 0;
	return stuck;
}

int host_watching(void)
{
	return watching;
}

int host_hosting(void)
{
	return watching && hosting != 0;
}

void host_forget(void)
{
	take();
	memset(made_used, 0, sizeof made_used);
	memset(hosted_used, 0, sizeof hosted_used);
	hosting = 0;
	give();
}

host_counts host_seen(void)
{
	take();
	const host_counts now = { counts.made, counts.registered, counts.unregistered };
	give();
	return now;
}
