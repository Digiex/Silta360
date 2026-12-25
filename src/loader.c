// Development loader: a title that loads silta360.xex from beside itself and exits; the plugin stays loaded until the
// console restarts. An app or dashboard does the same through silta_load (load.h), or siltaload.dll.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

#include "load.h"

static const char MODULE_NAME[] = "silta360.xex";

int main(void)
{
	xsdk_log_write("loader: kernel %u.%u.%u.%u", XboxKrnlVersion->major, XboxKrnlVersion->minor,
		XboxKrnlVersion->build, XboxKrnlVersion->qfe);
	char path[256];
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	const char *const slash = strrchr(self, '\\');
	if (!slash || snprintf(path, sizeof path, "%.*s\\%s", (int)(slash - self), self, MODULE_NAME) >= (int)sizeof path) {
		xsdk_log_write("loader: no folder in %s", self);
		return 1;
	}
	const int32_t status = silta_load(path);
	xsdk_log_write("loader: %s: %s, 0x%08X", path,
		status == 0 ? "loaded" : status == SILTA_LOAD_ALREADY ? "loaded already" : "not loaded", (unsigned)status);
	// Long enough for the plugin's thread to start before the title ends.
	if (status == 0)
		sleep(2);
	return status == 0 || status == SILTA_LOAD_ALREADY ? 0 : 1;
}
