// Development loader: a title that loads silta360.xex from beside itself as a system DLL and exits; the module
// stays loaded. For testing without a plugin slot in the console's launcher settings.
// Same method as xsdk's own plugin loader test: XexLoadImage type 8, called with the thread's process type set to 2.
// Kernel 17559 only, for the place of the process type.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include <unistd.h>

enum {
	KERNEL_BUILD = 17559,
	ORDINAL_XEX_LOAD_IMAGE = 0x199,
	LOAD_SYSTEM_DLL = 8,
	KTHREAD_PROCESS_TYPE = 0x73,
	PROCESS_TYPE_SYSTEM = 2,
	PCR_CURRENT_THREAD = 0x100,
};

static const char MODULE_NAME[] = "silta360.xex";
typedef NTSTATUS (*XexLoadImageCall)(const char *path, uint32_t type, uint32_t version, HANDLE *module);

int main(void)
{
	xsdk_log_write("loader: kernel %u.%u.%u.%u", XboxKrnlVersion->major, XboxKrnlVersion->minor,
		XboxKrnlVersion->build, XboxKrnlVersion->qfe);
	if (XboxKrnlVersion->build != KERNEL_BUILD) {
		xsdk_log_write("loader: not kernel %u; not loading", KERNEL_BUILD);
		return 1;
	}
	char path[256];
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	const char *const slash = strrchr(self, '\\');
	if (!slash || snprintf(path, sizeof path, "%.*s\\%s", (int)(slash - self), self, MODULE_NAME) >= (int)sizeof path) {
		xsdk_log_write("loader: no folder in %s", self);
		return 1;
	}
	HANDLE module;
	if (XexGetModuleHandle(MODULE_NAME, &module) == 0) {
		xsdk_log_write("loader: %s is loaded already, handle 0x%08X; not loading", MODULE_NAME, (unsigned)module);
		return 1;
	}
	HANDLE kernel;
	void *address = NULL;
	if (XexGetModuleHandle("xboxkrnl.exe", &kernel) != 0 ||
		!NT_SUCCESS(XexGetProcedureAddress(kernel, ORDINAL_XEX_LOAD_IMAGE, &address)) || !address) {
		xsdk_log_write("loader: XexLoadImage not found");
		return 1;
	}
	uint32_t region;
	__asm__ volatile("mr %0, 13" : "=r"(region));
	const uint32_t thread = *(volatile uint32_t *)(uintptr_t)(region + PCR_CURRENT_THREAD);
	volatile uint8_t *const type = (volatile uint8_t *)(uintptr_t)(thread + KTHREAD_PROCESS_TYPE);
	const uint8_t old_type = *type;
	xsdk_log_write("loader: loading %s, process type %u", path, old_type);
	module = 0;
	*type = PROCESS_TYPE_SYSTEM;
	const NTSTATUS status = ((XexLoadImageCall)address)(path, LOAD_SYSTEM_DLL, 0, &module);
	*type = old_type;
	xsdk_log_write("loader: XexLoadImage: 0x%08X, handle 0x%08X", (unsigned)status, (unsigned)module);
	if (NT_SUCCESS(status))
		sleep(2);
	return NT_SUCCESS(status) ? 0 : 1;
}
