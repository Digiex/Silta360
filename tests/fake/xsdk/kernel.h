// The few kernel calls src/slot.c makes, over files in memory, for tests/slot_test.c on a PC.
#pragma once
#include <stdint.h>

typedef void *HANDLE;
typedef int32_t NTSTATUS;
#define NT_SUCCESS(status) ((status) >= 0)
typedef struct { uint16_t length, maximum_length; const char *pointer; } ANSI_STRING;
typedef struct { HANDLE root; const ANSI_STRING *name; uint32_t attributes; } OBJECT_ATTRIBUTES;
typedef struct { NTSTATUS status; uint32_t information; } IO_STATUS_BLOCK;
enum { GENERIC_READ = 1, GENERIC_WRITE = 2, SYNCHRONIZE = 4, FILE_ATTRIBUTE_NORMAL = 0, FILE_SHARE_READ = 1,
	FILE_OPEN = 1, FILE_CREATE = 2, FILE_OVERWRITE_IF = 5, FILE_SYNCHRONOUS_IO_NONALERT = 0, FILE_NON_DIRECTORY_FILE = 0 };
extern const char *ExLoadedImageName;
NTSTATUS NtCreateFile(HANDLE *file, uint32_t access, const OBJECT_ATTRIBUTES *attributes, IO_STATUS_BLOCK *io,
	void *size, uint32_t file_attributes, uint32_t share, uint32_t disposition, uint32_t options);
NTSTATUS NtReadFile(HANDLE file, HANDLE event, void *a, void *b, IO_STATUS_BLOCK *io, void *out, uint32_t bytes,
	const uint64_t *start);
NTSTATUS NtWriteFile(HANDLE file, HANDLE event, void *a, void *b, IO_STATUS_BLOCK *io, const void *data,
	uint32_t bytes, const uint64_t *start);
NTSTATUS NtClose(HANDLE file);
