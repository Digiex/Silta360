// A websocket client over TLS, one connection, blocking with time limits. Text messages only.
#ifndef LINK_WS_H
#define LINK_WS_H
#include <stddef.h>
#include <stdint.h>

typedef struct ws ws;

// Roots for every connection: PEM text ending in a zero byte, |bytes| counting that zero. 0 when at least one parsed.
int ws_set_roots(const char *pem, size_t bytes);
// More roots, after ws_set_roots, in the same form. 0 when all of them parsed.
int ws_add_roots(const char *pem, size_t bytes);

// |url| is wss://host[:port][/path]. NULL when it can't connect; the reason is logged.
ws *ws_open(const char *url, uint32_t timeout_ms);
int ws_send_text(ws *socket, const char *text, size_t length); // 0 when sent.
int ws_ping(ws *socket);
// One whole text message into |out| with a zero after it. Its length; 0 when none came within |wait_ms|; below
// zero when the connection is over. Pings are answered inside.
int ws_receive(ws *socket, char *out, size_t size, uint32_t wait_ms);
void ws_close(ws *socket);
const char *ws_suite(ws *socket);
// Asks https://host/path for its headers only. Where the reply redirects to, with a zero after it, into |location|;
// 0 when it was a redirect and its target fit.
int ws_http_redirect(const char *url, char *location, size_t size, uint32_t timeout_ms);
#endif
