// Mbed TLS's allocator hook, on the platform's allocator.
#include <stddef.h>

#include "plat.h"

void *link_calloc(size_t count, size_t size)
{
	return size && count > (size_t)-1 / size ? NULL : plat_alloc(count * size);
}
