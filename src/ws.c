#include "ws.h"

#include <string.h>

#include "plat.h"

#include "mbedtls/base64.h"
#include "mbedtls/error.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

enum { HOST_LIMIT = 128, PATH_LIMIT = 128 };

struct ws {
	int tcp;
	uint32_t wait_ms; // How long the transport's receive may block.
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config config;
	int closed;
};

static mbedtls_x509_crt roots;
static int roots_loaded;

int ws_set_roots(const char *pem, size_t bytes)
{
	mbedtls_x509_crt_init(&roots);
	const int skipped = mbedtls_x509_crt_parse(&roots, (const uint8_t *)pem, bytes);
	roots_loaded = skipped >= 0 && roots.raw.len != 0;
	if (skipped)
		plat_log("ws: roots: parse result %d", skipped);
	return roots_loaded ? 0 : -1;
}

int ws_add_roots(const char *pem, size_t bytes)
{
	if (!roots_loaded)
		return ws_set_roots(pem, bytes);
	const int skipped = mbedtls_x509_crt_parse(&roots, (const uint8_t *)pem, bytes);
	if (skipped)
		plat_log("ws: more roots: parse result %d", skipped);
	return skipped ? -1 : 0;
}

static int random_bytes(void *context, unsigned char *out, size_t bytes)
{
	(void)context;
	plat_random(out, bytes);
	return 0;
}

static int transport_send(void *context, const unsigned char *data, size_t bytes)
{
	ws *socket = context;
	return plat_tcp_send(socket->tcp, data, (int)bytes) < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)bytes;
}

static int transport_receive(void *context, unsigned char *data, size_t bytes)
{
	ws *socket = context;
	const int got = plat_tcp_receive(socket->tcp, data, (int)bytes, socket->wait_ms);
	if (got == 0)
		return MBEDTLS_ERR_SSL_TIMEOUT;
	return got < 0 ? MBEDTLS_ERR_SSL_CONN_EOF : got;
}

static int send_all(ws *socket, const uint8_t *data, size_t bytes)
{
	while (bytes) {
		const int sent = mbedtls_ssl_write(&socket->ssl, data, bytes);
		if (sent <= 0)
			return -1;
		data += sent;
		bytes -= (size_t)sent;
	}
	return 0;
}

// Exactly |bytes|, waiting up to |wait_ms| for the first and 10 s for the rest. 1 when read, 0 on a timeout before
// the first byte, below zero when over.
static int receive_all(ws *socket, uint8_t *data, size_t bytes, uint32_t wait_ms)
{
	size_t have = 0;
	socket->wait_ms = wait_ms;
	while (have < bytes) {
		const int got = mbedtls_ssl_read(&socket->ssl, data + have, bytes - have);
		if (got == MBEDTLS_ERR_SSL_TIMEOUT && !have)
			return 0;
		if (got == MBEDTLS_ERR_SSL_WANT_READ || got == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
			continue;
		if (got <= 0)
			return -1;
		have += (size_t)got;
		socket->wait_ms = 10000;
	}
	return 1;
}

static int send_frame(ws *socket, uint8_t opcode, const uint8_t *payload, size_t length)
{
	uint8_t header[8];
	size_t header_bytes = 2;
	header[0] = 0x80 | opcode;
	if (length < 126) {
		header[1] = (uint8_t)(0x80 | length);
	} else if (length < 65536) {
		header[1] = 0x80 | 126;
		header[2] = (uint8_t)(length >> 8);
		header[3] = (uint8_t)length;
		header_bytes = 4;
	} else {
		return -1;
	}
	uint8_t *frame = plat_alloc(header_bytes + 4 + length);
	if (!frame)
		return -1;
	memcpy(frame, header, header_bytes);
	uint8_t *mask = frame + header_bytes;
	plat_random(mask, 4);
	for (size_t i = 0; i < length; i++)
		mask[4 + i] = payload[i] ^ mask[i & 3];
	const int result = send_all(socket, frame, header_bytes + 4 + length);
	plat_free(frame);
	return result;
}

// A TLS connection to the host of |url|, which starts with |scheme|; the host and path into |host| and |path|.
static ws *tls_open(const char *url, const char *scheme, char *host, char *path, uint32_t timeout_ms)
{
	uint16_t port = 443;
	strcpy(path, "/");
	if (strncmp(url, scheme, strlen(scheme)))
		return NULL;
	const char *at = url + strlen(scheme);
	size_t host_length = strcspn(at, ":/");
	if (!host_length || host_length >= HOST_LIMIT)
		return NULL;
	memcpy(host, at, host_length);
	host[host_length] = 0;
	at += host_length;
	if (*at == ':') {
		uint32_t value = 0;
		for (at++; *at >= '0' && *at <= '9'; at++)
			value = value * 10 + (uint32_t)(*at - '0');
		port = (uint16_t)value;
	}
	if (*at == '/' && strlen(at) < PATH_LIMIT)
		strcpy(path, at);

	ws *socket = plat_alloc(sizeof *socket);
	if (!socket)
		return NULL;
	socket->tcp = plat_tcp_connect(host, port, timeout_ms);
	if (socket->tcp < 0) {
		plat_log("ws: %s: no TCP connection", host);
		plat_free(socket);
		return NULL;
	}
	mbedtls_ssl_init(&socket->ssl);
	mbedtls_ssl_config_init(&socket->config);
	int result = mbedtls_ssl_config_defaults(&socket->config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
		MBEDTLS_SSL_PRESET_DEFAULT);
	mbedtls_ssl_conf_rng(&socket->config, random_bytes, NULL);
	mbedtls_ssl_conf_authmode(&socket->config, roots_loaded ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_NONE);
	if (roots_loaded)
		mbedtls_ssl_conf_ca_chain(&socket->config, &roots, NULL);
	if (!result)
		result = mbedtls_ssl_setup(&socket->ssl, &socket->config);
	if (!result)
		result = mbedtls_ssl_set_hostname(&socket->ssl, host);
	mbedtls_ssl_set_bio(&socket->ssl, socket, transport_send, transport_receive, NULL);
	socket->wait_ms = timeout_ms;
	while (!result) {
		result = mbedtls_ssl_handshake(&socket->ssl);
		if (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) {
			result = 0;
			continue;
		}
		break;
	}
	if (result) {
		plat_log("ws: %s: TLS failed: -0x%04X, verify flags 0x%08X", host, (unsigned)-result,
			(unsigned)mbedtls_ssl_get_verify_result(&socket->ssl));
		ws_close(socket);
		return NULL;
	}
	if (!roots_loaded)
		plat_log("ws: %s: certificate NOT checked (no roots loaded)", host);
	return socket;
}

// The header lines of a reply, up to the empty line, into |reply| with a zero after them. 0 when they came whole.
static int receive_headers(ws *socket, char *reply, size_t size, uint32_t timeout_ms)
{
	size_t have = 0;
	while (have < 4 || memcmp(reply + have - 4, "\r\n\r\n", 4)) {
		if (have + 1 >= size || receive_all(socket, (uint8_t *)reply + have, 1, timeout_ms) != 1) {
			reply[have] = 0;
			return -1;
		}
		have++;
	}
	reply[have] = 0;
	return 0;
}

int ws_http_redirect(const char *url, char *location, size_t size, uint32_t timeout_ms)
{
	char host[HOST_LIMIT], path[PATH_LIMIT], request[512];
	static const char HEADER[] = "\r\nlocation:";
	ws *socket = tls_open(url, "https://", host, path, timeout_ms);
	if (!socket)
		return -1;
	// Its own memory: the reply's headers are several kilobytes, too much for a small stack.
	enum { REPLY = 8192 };
	char *reply = plat_alloc(REPLY);
	const int request_length = plat_format(request, sizeof request,
		"HEAD %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: link-room\r\nConnection: close\r\n\r\n", path, host);
	int found = -1;
	if (reply && request_length > 0 && !send_all(socket, (const uint8_t *)request, (size_t)request_length) &&
		!receive_headers(socket, reply, REPLY, timeout_ms) && !strncmp(reply, "HTTP/1.1 30", 11)) {
		for (char *at = reply; *at && found; at++) {
			size_t same = 0;
			while (same < sizeof HEADER - 1 && (at[same] | (at[same] >= 'A' && at[same] <= 'Z' ? 0x20 : 0)) == HEADER[same])
				same++;
			if (same < sizeof HEADER - 1)
				continue;
			const char *value = at + same;
			while (*value == ' ')
				value++;
			const size_t length = strcspn(value, "\r\n");
			if (length < size) {
				memcpy(location, value, length);
				location[length] = 0;
				found = 0;
			}
		}
	}
	plat_free(reply);
	ws_close(socket);
	return found;
}

ws *ws_open(const char *url, uint32_t timeout_ms)
{
	char host[HOST_LIMIT], path[PATH_LIMIT];
	ws *socket = tls_open(url, "wss://", host, path, timeout_ms);
	if (!socket)
		return NULL;
	// The upgrade. The accept value is not checked: TLS already says who answers.
	uint8_t nonce[16];
	char key[32], request[512];
	size_t key_length = 0;
	plat_random(nonce, sizeof nonce);
	mbedtls_base64_encode((uint8_t *)key, sizeof key, &key_length, nonce, sizeof nonce);
	key[key_length] = 0;
	const int request_length = plat_format(request, sizeof request,
		"GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
		"Sec-WebSocket-Version: 13\r\nUser-Agent: link-room\r\n\r\n", path, host, key);
	char reply[1024];
	const int upgraded = request_length > 0 && !send_all(socket, (const uint8_t *)request, (size_t)request_length) &&
		!receive_headers(socket, reply, sizeof reply, timeout_ms);
	if (!upgraded || strncmp(reply, "HTTP/1.1 101", 12)) {
		reply[60] = 0;
		plat_log("ws: %s: no upgrade: %s", host, reply);
		ws_close(socket);
		return NULL;
	}
	return socket;
}

const char *ws_suite(ws *socket)
{
	return mbedtls_ssl_get_ciphersuite(&socket->ssl);
}

int ws_send_text(ws *socket, const char *text, size_t length)
{
	return socket->closed ? -1 : send_frame(socket, 1, (const uint8_t *)text, length);
}

int ws_ping(ws *socket)
{
	return socket->closed ? -1 : send_frame(socket, 9, NULL, 0);
}

int ws_receive(ws *socket, char *out, size_t size, uint32_t wait_ms)
{
	size_t length = 0;
	int text = 0;
	if (socket->closed)
		return -1;
	for (;;) {
		uint8_t header[2], extended[8];
		const int got = receive_all(socket, header, 2, length ? 10000 : wait_ms);
		if (got <= 0) {
			if (got < 0 || length)
				socket->closed = 1;
			return got < 0 || length ? -1 : 0;
		}
		const uint8_t opcode = header[0] & 15;
		uint64_t payload = header[1] & 127;
		const size_t extra = payload == 126 ? 2 : payload == 127 ? 8 : 0;
		if (header[1] & 0x80 || (extra && receive_all(socket, extended, extra, 10000) != 1)) {
			socket->closed = 1;
			return -1;
		}
		if (extra) {
			payload = 0;
			for (size_t i = 0; i < extra; i++)
				payload = payload << 8 | extended[i];
		}
		if (opcode >= 8) {
			uint8_t control[125];
			if (payload > sizeof control || (payload && receive_all(socket, control, (size_t)payload, 10000) != 1) ||
				opcode == 8) {
				socket->closed = 1;
				return -1;
			}
			if (opcode == 9 && send_frame(socket, 10, control, (size_t)payload)) {
				socket->closed = 1;
				return -1;
			}
			if (!length && !text)
				wait_ms = 0; // Something came; look once more without waiting, then report none.
			continue;
		}
		if (opcode == 1 || opcode == 2)
			text = 1;
		// A message that doesn't fit is read and dropped.
		const int fits = payload < size && length + payload < size;
		uint64_t rest = payload;
		while (rest) {
			uint8_t waste[256];
			const size_t part = fits ? (size_t)rest : rest < sizeof waste ? (size_t)rest : sizeof waste;
			if (receive_all(socket, fits ? (uint8_t *)out + length : waste, part, 10000) != 1) {
				socket->closed = 1;
				return -1;
			}
			if (fits)
				length += part;
			rest -= part;
		}
		if (!fits)
			length = size; // Marks the message as lost.
		if (header[0] & 0x80) {
			if (length >= size) {
				plat_log("ws: dropped a message over %u bytes", (unsigned)size);
				length = 0;
				text = 0;
				continue;
			}
			out[length] = 0;
			return (int)length;
		}
	}
}

void ws_close(ws *socket)
{
	if (!socket)
		return;
	mbedtls_ssl_free(&socket->ssl);
	mbedtls_ssl_config_free(&socket->config);
	plat_tcp_close(socket->tcp);
	plat_free(socket);
}
