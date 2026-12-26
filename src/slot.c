// See slot.h. The launcher looks for launch.ini on the USB drives first and then on the hard drive; this code
// uses the first of those it finds on the first USB drive and the hard drive, the two it can name the plugin's
// place on.
#include "slot.h"

#include <stddef.h>

#include "xsdk/kernel.h"

enum { FILE_MAX = 48 * 1024, PATH_MAX_ = 200, SLOTS = 5 };

static const struct {
	const char *device, *launcher;
} drives[] = {
	{ "\\Device\\Mass0\\", "Usb:\\" },
	{ "\\Device\\Harddisk0\\Partition1\\", "Hdd:\\" },
};

static char text[FILE_MAX], changed[FILE_MAX + PATH_MAX_ + 8];
static volatile uint32_t busy;

static uint32_t length_of(const char *s)
{
	uint32_t n = 0;
	while (s[n])
		n++;
	return n;
}

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static int starts(const char *s, const char *prefix)
{
	for (; *prefix; s++, prefix++)
		if (lower(*s) != lower(*prefix))
			return 0;
	return 1;
}

static NTSTATUS open_file(const char *path, uint32_t access, uint32_t disposition, HANDLE *file)
{
	const uint16_t bytes = (uint16_t)length_of(path);
	const ANSI_STRING name = { .length = bytes, .maximum_length = (uint16_t)(bytes + 1), .pointer = path };
	const OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io_status;
	return NtCreateFile(file, access | SYNCHRONIZE, &attributes, &io_status, NULL, FILE_ATTRIBUTE_NORMAL,
		FILE_SHARE_READ, disposition, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
}

// The file's bytes into text, with a 0 after them; -1 without the file, -2 when it is too large or unreadable.
static int32_t read_file(const char *path)
{
	HANDLE file;
	if (!NT_SUCCESS(open_file(path, GENERIC_READ, FILE_OPEN, &file)))
		return -1;
	IO_STATUS_BLOCK io_status = { 0 };
	const uint64_t start = 0;
	const NTSTATUS status = NtReadFile(file, 0, NULL, NULL, &io_status, text, FILE_MAX, &start);
	(void)NtClose(file);
	if (!NT_SUCCESS(status) || io_status.information >= FILE_MAX)
		return -2;
	text[io_status.information] = 0;
	return (int32_t)io_status.information;
}

static int write_file(const char *path, const char *data, uint32_t bytes, uint32_t disposition)
{
	HANDLE file;
	if (!NT_SUCCESS(open_file(path, GENERIC_WRITE, disposition, &file)))
		return -1;
	IO_STATUS_BLOCK io_status = { 0 };
	const uint64_t start = 0;
	const NTSTATUS status = NtWriteFile(file, 0, NULL, NULL, &io_status, data, bytes, &start);
	(void)NtClose(file);
	return NT_SUCCESS(status) && io_status.information == bytes ? 0 : -1;
}

// The plugin's place as the launcher writes it, from the running title's folder and |relative|. 0 when it fits.
static int launcher_path(const char *relative, char *out)
{
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	uint32_t folder = 0;
	for (uint32_t i = 0; self[i]; i++)
		if (self[i] == '\\')
			folder = i + 1;
	for (uint32_t d = 0; d < sizeof drives / sizeof drives[0]; d++) {
		const uint32_t device = length_of(drives[d].device), launcher = length_of(drives[d].launcher);
		if (!starts(self, drives[d].device) || folder < device)
			continue;
		const uint32_t middle = folder - device, last = length_of(relative);
		if (!last || launcher + middle + last >= PATH_MAX_)
			return -1;
		uint32_t at = 0;
		for (uint32_t i = 0; i < launcher; i++)
			out[at++] = drives[d].launcher[i];
		for (uint32_t i = 0; i < middle; i++)
			out[at++] = self[device + i];
		for (uint32_t i = 0; i <= last; i++)
			out[at++] = relative[i];
		return 0;
	}
	return -1;
}

// A "pluginN = value" line starting at |line|: where its value starts and ends (spaces trimmed). 0 when the line
// is one.
static int slot_line(const char *line, const char **value, const char **value_end)
{
	const char *at = line;
	while (*at == ' ' || *at == '\t')
		at++;
	if (!starts(at, "plugin") || at[6] < '1' || at[6] > '0' + SLOTS)
		return -1;
	at += 7;
	while (*at == ' ' || *at == '\t')
		at++;
	if (*at != '=')
		return -1;
	at++;
	while (*at == ' ' || *at == '\t')
		at++;
	const char *end = at;
	while (*end && *end != '\r' && *end != '\n')
		end++;
	while (end > at && (end[-1] == ' ' || end[-1] == '\t'))
		end--;
	*value = at;
	*value_end = end;
	return 0;
}

static int same(const char *value, const char *value_end, const char *path)
{
	const uint32_t bytes = (uint32_t)(value_end - value);
	if (bytes != length_of(path))
		return 0;
	for (uint32_t i = 0; i < bytes; i++)
		if (lower(value[i]) != lower(path[i]))
			return 0;
	return 1;
}

// The first launch.ini there is, read into text; its path into |path|. Its length, -1 with none, -2 unreadable.
static int32_t find_file(char *path)
{
	static const char NAME[] = "launch.ini";
	for (uint32_t d = 0; d < sizeof drives / sizeof drives[0]; d++) {
		uint32_t at = 0;
		for (uint32_t i = 0; drives[d].device[i]; i++)
			path[at++] = drives[d].device[i];
		for (uint32_t i = 0; i < sizeof NAME; i++)
			path[at++] = NAME[i];
		const int32_t bytes = read_file(path);
		if (bytes != -1)
			return bytes;
	}
	return -1;
}

// What silta_slot_set does, with on < 0 for only looking.
static int32_t slot(const char *relative, int32_t on)
{
	static const char BEFORE[] = ".before-silta360";
	char plugin[PATH_MAX_], file[96], before[96 + sizeof BEFORE];
	if (!relative || launcher_path(relative, plugin))
		return SILTA_SLOT_PATH;
	const int32_t bytes = find_file(file);
	if (bytes == -1)
		return SILTA_SLOT_NO_FILE;
	if (bytes < 0)
		return bytes == -2 ? SILTA_SLOT_BIG : SILTA_SLOT_IO;
	const char *ours = NULL, *ours_end = NULL, *free_at = NULL;
	for (const char *line = text; *line;) {
		const char *value, *value_end;
		if (!slot_line(line, &value, &value_end)) {
			if (same(value, value_end, plugin)) {
				ours = value;
				ours_end = value_end;
			} else if (value == value_end && !free_at) {
				free_at = value;
			}
		}
		while (*line && *line != '\n')
			line++;
		if (*line)
			line++;
	}
	if (on < 0 || (on && ours) || (!on && !ours))
		return ours ? SILTA_SLOT_ON : SILTA_SLOT_OFF;
	if (on && !free_at)
		return SILTA_SLOT_FULL;
	// The file as it was, kept once: a later change must not replace the copy from before the first.
	uint32_t at = 0;
	for (uint32_t i = 0; file[i]; i++)
		before[at++] = file[i];
	for (uint32_t i = 0; i < sizeof BEFORE; i++)
		before[at++] = BEFORE[i];
	(void)write_file(before, text, (uint32_t)bytes, FILE_CREATE);
	// Everything but the one value stays byte for byte.
	const char *cut = on ? free_at : ours, *resume = on ? free_at : ours_end;
	uint32_t out = 0;
	for (const char *c = text; c < cut; c++)
		changed[out++] = *c;
	if (on) {
		// "plugin3 =" with nothing after it gets a space before the value.
		if (cut > text && cut[-1] == '=')
			changed[out++] = ' ';
		for (uint32_t i = 0; plugin[i]; i++)
			changed[out++] = plugin[i];
	}
	for (const char *c = resume; *c; c++)
		changed[out++] = *c;
	if (write_file(file, changed, out, FILE_OVERWRITE_IF))
		return SILTA_SLOT_IO;
	return on ? SILTA_SLOT_ON : SILTA_SLOT_OFF;
}

int32_t silta_slot_state(const char *relative)
{
	if (__sync_lock_test_and_set(&busy, 1))
		return SILTA_SLOT_IO;
	const int32_t result = slot(relative, -1);
	__sync_lock_release(&busy);
	return result;
}

int32_t silta_slot_set(const char *relative, int32_t on)
{
	if (__sync_lock_test_and_set(&busy, 1))
		return SILTA_SLOT_IO;
	const int32_t result = slot(relative, on != 0);
	__sync_lock_release(&busy);
	return result;
}
