// Development test title: puts a system message box on screen, loads the plugin from beside itself while the box
// waits, and logs how long the plugin takes to answer. A plugin whose start waits for the dialog answers only
// after the box is closed. Close the box after the 20 seconds of the test; the title waits for that.
#include <stdint.h>
#include <unistd.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

#include "load.h"

int main(void)
{
	static const uint16_t TITLE[] = { 'S', 'i', 'l', 't', 'a', '3', '6', '0', 0 };
	static const uint16_t TEXT[] = { 'D', 'i', 'a', 'l', 'o', 'g', ' ', 't', 'e', 's', 't', 0 };
	static const uint16_t OK[] = { 'O', 'K', 0 };
	static const uint16_t *const BUTTONS[] = { OK };
	static XAM_OVERLAPPED overlapped;
	static uint32_t pressed;
	const uint32_t shown = XamShowMessageBoxUI(0, TITLE, TEXT, 1, BUTTONS, 0, 0, &pressed, &overlapped);
	xsdk_log_write("dialogtest: message box: %u (997 means it is up)", (unsigned)shown);
	sleep(3);
	const int32_t loaded = silta_load_near("silta360.xex");
	xsdk_log_write("dialogtest: load: 0x%08X", (unsigned)loaded);
	const int64_t tenth_of_a_second = -10000ll * 100;
	int answered = -1;
	for (int tenth = 0; tenth < 200; tenth++) {
		silta_state_t state = { 0 };
		if (answered < 0 && silta_state(&state, sizeof state) == 0 && state.bytes) {
			answered = tenth;
			xsdk_log_write("dialogtest: the plugin answered %d.%d s after the load", tenth / 10, tenth % 10);
		}
		(void)KeDelayExecutionThread(0, 0, &tenth_of_a_second);
	}
	if (answered < 0)
		xsdk_log_write("dialogtest: the plugin did NOT answer in 20 s");
	// A title that ends with its message box still up leaves the console on the start-up logo: wait for it.
	for (int second = 0; overlapped.result == 997 && second < 120; second++)
		sleep(1);
	xsdk_log_write("dialogtest: done, the box %s", overlapped.result == 997 ? "is STILL UP" : "was closed");
	return 0;
}
