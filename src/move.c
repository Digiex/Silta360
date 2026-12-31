// See move.h. No C library: this is part of siltaload.dll.
#include "move.h"

#include <stddef.h>

#include "xsdk/kernel.h"

enum { PATH_BYTES = 260, SHARE_DELETE = 4 };

// The title's folder and |relative| after it. 0 when it fits and stays in the folder.
static int path_of(const char *relative, char out[PATH_BYTES])
{
	const char *const self = ExLoadedImageName ? ExLoadedImageName : "";
	uint32_t folder = 0, bytes = 0;
	for (uint32_t i = 0; self[i]; i++)
		if (self[i] == '\\')
			folder = i + 1;
	while (relative && relative[bytes])
		bytes++;
	if (!folder || !bytes || folder + bytes >= PATH_BYTES || relative[0] == '\\')
		return -1;
	for (uint32_t i = 0; i < bytes; i++) {
		const int first = i == 0 || relative[i - 1] == '\\';
		if (relative[i] == '/' || relative[i] == ':' || (first && relative[i] == '.' && relative[i + 1] == '.'))
			return -1;
	}
	for (uint32_t i = 0; i < folder; i++)
		out[i] = self[i];
	for (uint32_t i = 0; i <= bytes; i++)
		out[folder + i] = relative[i];
	return 0;
}

int32_t silta_move(const char *from, const char *to, int32_t replace)
{
	char source[PATH_BYTES], target[PATH_BYTES];
	if (path_of(from, source) || path_of(to, target))
		return -1;
	uint16_t source_bytes = 0, target_bytes = 0;
	while (source[source_bytes])
		source_bytes++;
	while (target[target_bytes])
		target_bytes++;
	const ANSI_STRING name = { .length = source_bytes, .maximum_length = (uint16_t)(source_bytes + 1), .pointer = source };
	const OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io_status;
	HANDLE file;
	// Shared with every other open of the file: one in use is held open by whoever uses it.
	NTSTATUS status = NtCreateFile(&file, DELETE | SYNCHRONIZE, &attributes, &io_status, NULL, FILE_ATTRIBUTE_NORMAL,
		FILE_SHARE_READ | FILE_SHARE_WRITE | SHARE_DELETE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT);
	if (!NT_SUCCESS(status))
		return status < 0 ? status : -1;
	const FILE_RENAME_INFORMATION information = { .replace_if_exists = replace != 0,
		.name = { .length = target_bytes, .maximum_length = (uint16_t)(target_bytes + 1), .pointer = target } };
	status = NtSetInformationFile(file, &io_status, &information, sizeof information, FILE_RENAME_INFORMATION_CLASS);
	(void)NtClose(file);
	return NT_SUCCESS(status) ? 0 : status < 0 ? status : -1;
}
