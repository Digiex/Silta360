// The kernel loads a system DLL only for a thread of the system process, so the load runs on a thread made for it
// with that flag. No C library: this file is also a title DLL of its own (load_dll.c).
#include "load.h"

#include <stddef.h>

#include "xsdk/kernel.h"

enum {
	ORDINAL_XEX_LOAD_IMAGE = 0x199,
	LOAD_SYSTEM_DLL = 8,
	STACK_BYTES = 64 * 1024,
	// A thread of the system process, on hardware thread 4.
	THREAD_FLAGS = 2 | 1u << (24 + 4),
	POLL_MS = 20,
	TIMEOUT_MS = 15000,
};

typedef NTSTATUS (*XexLoadImageCall)(const char *path, uint32_t type, uint32_t version, HANDLE *module);

static struct {
	volatile uint32_t busy;
	volatile uint32_t done;
	volatile int32_t status;
	XexLoadImageCall call;
	const char *path;
} job;

static const char *file_name(const char *path)
{
	const char *name = path;
	for (const char *p = path; *p; p++)
		if (*p == '\\')
			name = p + 1;
	return name;
}

static uint32_t run(void *context)
{
	(void)context;
	HANDLE module = 0;
	job.status = job.call(job.path, LOAD_SYSTEM_DLL, 0, &module);
	job.done = 1;
	return 0;
}

int32_t silta_is_loaded(const char *name)
{
	HANDLE module;
	return name && XexGetModuleHandle(name, &module) == 0;
}

int32_t silta_load(const char *path)
{
	if (!path || !*file_name(path))
		return SILTA_LOAD_BAD_PATH;
	if (silta_is_loaded(file_name(path)))
		return SILTA_LOAD_ALREADY;
	if (__sync_lock_test_and_set(&job.busy, 1))
		return SILTA_LOAD_BUSY;
	// Looked up, not imported: a title that imports the kernel's loader doesn't start under some dashboards.
	HANDLE kernel;
	void *address = NULL;
	if (XexGetModuleHandle("xboxkrnl.exe", &kernel) != 0 ||
		!NT_SUCCESS(XexGetProcedureAddress(kernel, ORDINAL_XEX_LOAD_IMAGE, &address)) || !address) {
		__sync_lock_release(&job.busy);
		return SILTA_LOAD_NO_KERNEL_CALL;
	}
	job.call = (XexLoadImageCall)address;
	job.path = path;
	job.done = 0;
	HANDLE thread = 0;
	uint32_t id = 0;
	if (!NT_SUCCESS(ExCreateThread(&thread, STACK_BYTES, &id, NULL, (void *)run, NULL, THREAD_FLAGS))) {
		__sync_lock_release(&job.busy);
		return SILTA_LOAD_NO_THREAD;
	}
	(void)NtClose(thread);
	const int64_t interval = -10000ll * POLL_MS;
	for (uint32_t waited = 0; !job.done; waited += POLL_MS) {
		// The thread still reads the job, so it stays taken: later calls answer SILTA_LOAD_BUSY.
		if (waited >= TIMEOUT_MS)
			return SILTA_LOAD_TIMEOUT;
		(void)KeDelayExecutionThread(0, 0, &interval);
	}
	const int32_t status = job.status;
	__sync_lock_release(&job.busy);
	return status;
}

// The folder of the running title, then relative: where an app keeps the plugin it ships with.
int32_t silta_load_near(const char *relative)
{
	static char path[260]; // Static: a load that timed out may still read it.
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	uint32_t folder = 0, bytes = 0;
	for (uint32_t i = 0; self[i]; i++)
		if (self[i] == '\\')
			folder = i + 1;
	while (relative && relative[bytes])
		bytes++;
	if (!folder || !bytes || folder + bytes >= sizeof path)
		return SILTA_LOAD_BAD_PATH;
	for (uint32_t i = 0; i < folder; i++)
		path[i] = self[i];
	for (uint32_t i = 0; i <= bytes; i++)
		path[folder + i] = relative[i];
	return silta_load(path);
}
