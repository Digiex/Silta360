// src/slot.c on a PC, over files in memory:
//   gcc -Itests/fake -Isrc tests/slot_test.c src/slot.c -o slot_test && ./slot_test
#include <stdio.h>
#include <string.h>

#include "slot.h"
#include "xsdk/kernel.h"

const char *ExLoadedImageName = "\\Device\\Harddisk0\\Partition1\\Apps\\Silta360\\default.xex";

static struct {
	char name[128], data[65536];
	uint32_t bytes;
	int used;
} files[4];

static int find(const char *name)
{
	for (int i = 0; i < 4; i++)
		if (files[i].used && !strcmp(files[i].name, name))
			return i;
	return -1;
}

static void put(const char *name, const char *data)
{
	int at = find(name);
	for (int i = 0; at < 0 && i < 4; i++)
		if (!files[i].used)
			at = i;
	files[at].used = 1;
	strcpy(files[at].name, name);
	files[at].bytes = (uint32_t)strlen(data);
	memcpy(files[at].data, data, files[at].bytes);
}

NTSTATUS NtCreateFile(HANDLE *file, uint32_t access, const OBJECT_ATTRIBUTES *attributes, IO_STATUS_BLOCK *io,
	void *size, uint32_t file_attributes, uint32_t share, uint32_t disposition, uint32_t options)
{
	(void)access, (void)io, (void)size, (void)file_attributes, (void)share, (void)options;
	int at = find(attributes->name->pointer);
	if (disposition == FILE_OPEN && at < 0)
		return -1;
	if (disposition == FILE_CREATE && at >= 0)
		return -1;
	if (at < 0) {
		put(attributes->name->pointer, "");
		at = find(attributes->name->pointer);
	}
	*file = &files[at];
	return 0;
}

NTSTATUS NtReadFile(HANDLE file, HANDLE event, void *a, void *b, IO_STATUS_BLOCK *io, void *out, uint32_t bytes,
	const uint64_t *start)
{
	(void)event, (void)a, (void)b, (void)start;
	const uint32_t have = ((typeof(&files[0]))file)->bytes, give = have < bytes ? have : bytes;
	memcpy(out, ((typeof(&files[0]))file)->data, give);
	io->information = give;
	return 0;
}

NTSTATUS NtWriteFile(HANDLE file, HANDLE event, void *a, void *b, IO_STATUS_BLOCK *io, const void *data,
	uint32_t bytes, const uint64_t *start)
{
	(void)event, (void)a, (void)b, (void)start;
	memcpy(((typeof(&files[0]))file)->data, data, bytes);
	((typeof(&files[0]))file)->bytes = bytes;
	io->information = bytes;
	return 0;
}

NTSTATUS NtClose(HANDLE file)
{
	(void)file;
	return 0;
}

static int failures;

static void check(const char *what, int ok)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

static const char *content(const char *name)
{
	static char text[65537];
	const int at = find(name);
	if (at < 0)
		return "(no file)";
	memcpy(text, files[at].data, files[at].bytes);
	text[files[at].bytes] = 0;
	return text;
}

int main(void)
{
	static const char INI[] = "\\Device\\Harddisk0\\Partition1\\launch.ini";
	static const char BEFORE[] = "\\Device\\Harddisk0\\Partition1\\launch.ini.before-silta360";
	static const char ORIGINAL[] = "[Paths]\r\nDefault = Hdd:\\a.xex\r\n[Plugins]\r\nplugin1 = Hdd:\\one.xex\r\n"
		"plugin2 =\r\nplugin3 = \r\nplugin4 =\r\nplugin5 =\r\n[Settings]\r\nnxemini = true\r\n";
	check("no file", silta_slot_state("silta360.xex") == SILTA_SLOT_NO_FILE);
	put(INI, ORIGINAL);
	check("off at first", silta_slot_state("silta360.xex") == SILTA_SLOT_OFF);
	check("turned on", silta_slot_set("silta360.xex", 1) == SILTA_SLOT_ON);
	check("first free slot holds the path", strstr(content(INI), "plugin2 = Hdd:\\Apps\\Silta360\\silta360.xex\r\nplugin3 = \r\n") != NULL);
	check("the rest is untouched", strstr(content(INI), "plugin1 = Hdd:\\one.xex\r\n") && strstr(content(INI), "[Settings]\r\nnxemini = true\r\n"));
	check("the file before is kept", !strcmp(content(BEFORE), ORIGINAL));
	check("state says on", silta_slot_state("silta360.xex") == SILTA_SLOT_ON);
	check("on again changes nothing", silta_slot_set("silta360.xex", 1) == SILTA_SLOT_ON && !strstr(content(INI), "plugin3 = Hdd"));
	check("another file name is its own plugin", silta_slot_state("other.xex") == SILTA_SLOT_OFF);
	check("turned off", silta_slot_set("silta360.xex", 0) == SILTA_SLOT_OFF);
	check("back to the bytes before, but for the space", !strcmp(content(INI),
		"[Paths]\r\nDefault = Hdd:\\a.xex\r\n[Plugins]\r\nplugin1 = Hdd:\\one.xex\r\nplugin2 = \r\nplugin3 = \r\nplugin4 =\r\nplugin5 =\r\n[Settings]\r\nnxemini = true\r\n"));
	check("the kept copy is still the first", !strcmp(content(BEFORE), ORIGINAL));
	put(INI, "plugin1 = a\nplugin2 = b\nplugin3 = c\nplugin4 = d\nplugin5 = e\n");
	check("full", silta_slot_set("silta360.xex", 1) == SILTA_SLOT_FULL);
	put(INI, "PLUGIN1 = hdd:\\apps\\silta360\\SILTA360.XEX\n");
	check("found whatever the letters' case", silta_slot_state("silta360.xex") == SILTA_SLOT_ON);
	ExLoadedImageName = "\\Device\\Cdrom0\\default.xex";
	check("a drive the launcher has no name for", silta_slot_state("silta360.xex") == SILTA_SLOT_PATH);
	printf(failures ? "%d FAILED\n" : "PASS\n", failures);
	return failures != 0;
}
