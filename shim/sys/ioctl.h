// Only the names libjuice asks for; the calls are in juice_shim.c.
#ifndef LINK_SYS_IOCTL_H
#define LINK_SYS_IOCTL_H
#define FIONBIO 0x8004667E
int ioctl(int handle, unsigned long request, ...);
#endif
