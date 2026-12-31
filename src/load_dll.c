// siltaload.dll: silta_load for apps that call native code by ordinal, such as .NET apps on the Xbox 360 ADK:
//   [DllImport("siltaload.dll", EntryPoint = "#1")] static extern int silta_load(string path);
//   [DllImport("siltaload.dll", EntryPoint = "#2")] static extern int silta_is_loaded(string name);
//   [DllImport("siltaload.dll", EntryPoint = "#3")] static extern int silta_request(string command);
//   [DllImport("siltaload.dll", EntryPoint = "#4")] static extern int silta_state(byte[] state, uint bytes);
//   [DllImport("siltaload.dll", EntryPoint = "#5")] static extern int silta_load_near(string relative);
//   [DllImport("siltaload.dll", EntryPoint = "#6")] static extern int silta_slot_state(string relative);
//   [DllImport("siltaload.dll", EntryPoint = "#7")] static extern int silta_slot_set(string relative, int on);
//   [DllImport("siltaload.dll", EntryPoint = "#8")] static extern int silta_move(string from, string to, int replace);
#include "load.h"
#include "move.h"
#include "slot.h"

#include "xsdk/export.h"
#include "xsdk/kernel.h"

uint32_t DllMain(HANDLE module, uint32_t reason, void *reserved)
{
	(void)module;
	(void)reason;
	(void)reserved;
	return 1;
}

XSDK_EXPORT(1, silta_load);
XSDK_EXPORT(2, silta_is_loaded);
XSDK_EXPORT(3, silta_request);
XSDK_EXPORT(4, silta_state);
XSDK_EXPORT(5, silta_load_near);
XSDK_EXPORT(6, silta_slot_state);
XSDK_EXPORT(7, silta_slot_set);
XSDK_EXPORT(8, silta_move);
