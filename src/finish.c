// update.xex: finishes an update of the app. The app replaces every file of its own but its running program,
// default.xex, which its runtime holds open; it then starts this, which moves the old program into bak, the new one
// into its place, and starts it. The app's start does the rest (docs/UPDATER.md).
#include <stdio.h>
#include <sys/stat.h>

#include "move.h"

#include "xsdk/log.h"
#include "xsdk/xam.h"

static const char PROGRAM[] = "game:\\default.xex", STAGED[] = "game:\\_update\\files\\default.xex",
	RETIRED_FOLDER[] = "game:\\bak", RETIRED[] = "game:\\bak\\default.xex";

static int there(const char *path)
{
	struct stat info;
	return stat(path, &info) == 0;
}

int main(void)
{
	// Each step looks at what is there: this can be started again after being cut short at any point.
	if (there(STAGED)) {
		if (there(PROGRAM)) {
			(void)mkdir(RETIRED_FOLDER, 0777);
			const int32_t status = there(RETIRED) ? -1 : silta_move("default.xex", "bak\\default.xex", 0);
			if (status != 0) {
				xsdk_log_write("update: the old program stays, 0x%08X", (unsigned)status);
				return 1; // To the dashboard: the app would only start this again.
			}
		}
		const int32_t status = silta_move("_update\\files\\default.xex", "default.xex", 0);
		if (status != 0) {
			xsdk_log_write("update: the new program is not in place, 0x%08X", (unsigned)status);
			(void)silta_move("bak\\default.xex", "default.xex", 0);
			return 1;
		}
	}
	if (!there(PROGRAM))
		return 1;
	(void)xsdk_launch(PROGRAM, NULL, 0);
	return 1;
}
