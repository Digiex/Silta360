// secp256k1's two failure calls, which it otherwise sends to stderr and abort.
#include "plat.h"

void link_exit(int code);

void secp256k1_default_illegal_callback_fn(const char *text, void *data)
{
	(void)data;
	plat_log("secp256k1: illegal argument: %s", text);
	link_exit(1);
}

void secp256k1_default_error_callback_fn(const char *text, void *data)
{
	(void)data;
	plat_log("secp256k1: internal error: %s", text);
	link_exit(1);
}
