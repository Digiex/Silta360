// siltaload.dll: silta_load for apps that call native code by ordinal, such as .NET apps on the Xbox 360 ADK:
//   [DllImport("siltaload.dll", EntryPoint = "#1")] static extern int silta_load(string path);
//   [DllImport("siltaload.dll", EntryPoint = "#2")] static extern int silta_is_loaded(string name);
#include "load.h"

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
