#include "nostr.h"

#include <string.h>

#include "plat.h"

#include "mbedtls/base64.h"
#include "mbedtls/gcm.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "secp256k1.h"
#include "secp256k1_extrakeys.h"
#include "secp256k1_schnorrsig.h"

enum { NONCE_BYTES = 12, TAG_BYTES = 16 };

static secp256k1_context *curve(void)
{
	static secp256k1_context *context;
	if (!context) {
		context = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
		uint8_t seed[32];
		plat_random(seed, sizeof seed);
		if (context && !secp256k1_context_randomize(context, seed))
			context = NULL;
	}
	return context;
}

int nostr_keys_generate(nostr_keys *keys)
{
	secp256k1_context *context = curve();
	if (!context)
		return -1;
	for (int attempt = 0; attempt < 16; attempt++) {
		secp256k1_keypair pair;
		secp256k1_xonly_pubkey public_key;
		plat_random(keys->secret, sizeof keys->secret);
		if (secp256k1_keypair_create(context, &pair, keys->secret) &&
			secp256k1_keypair_xonly_pub(context, &public_key, NULL, &pair) &&
			secp256k1_xonly_pubkey_serialize(context, keys->public_key, &public_key))
			return 0;
	}
	return -1;
}

void nostr_derive(uint8_t out[32], const uint8_t *secret, size_t secret_bytes, const char *label)
{
	mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), NULL, 0, secret, secret_bytes, (const uint8_t *)label,
		strlen(label), out, 32);
}

int nostr_seal(buffer *out, const uint8_t key[32], const uint8_t *plain, size_t plain_bytes, const char *context)
{
	const size_t sealed_bytes = NONCE_BYTES + plain_bytes + TAG_BYTES;
	uint8_t *sealed = plat_alloc(sealed_bytes);
	if (!sealed)
		return -1;
	plat_random(sealed, NONCE_BYTES);
	mbedtls_gcm_context gcm;
	mbedtls_gcm_init(&gcm);
	int result = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256);
	if (!result)
		result = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, plain_bytes, sealed, NONCE_BYTES,
			(const uint8_t *)context, strlen(context), plain, sealed + NONCE_BYTES, TAG_BYTES,
			sealed + NONCE_BYTES + plain_bytes);
	mbedtls_gcm_free(&gcm);
	size_t written = 0;
	if (!result && !out->overflow)
		result = mbedtls_base64_encode((uint8_t *)out->text + out->length, out->size - out->length, &written, sealed,
			sealed_bytes);
	plat_free(sealed);
	if (result) {
		out->overflow = 1;
		return -1;
	}
	out->length += written;
	return 0;
}

int nostr_open(uint8_t *out, size_t size, const uint8_t key[32], const char *sealed, size_t sealed_length,
	const char *context)
{
	uint8_t *bytes = plat_alloc(sealed_length + 1);
	if (!bytes)
		return -1;
	size_t count = 0;
	int plain_bytes = -1;
	if (!mbedtls_base64_decode(bytes, sealed_length, &count, (const uint8_t *)sealed, sealed_length) &&
		count >= NONCE_BYTES + TAG_BYTES && count - NONCE_BYTES - TAG_BYTES < size) {
		const size_t length = count - NONCE_BYTES - TAG_BYTES;
		mbedtls_gcm_context gcm;
		mbedtls_gcm_init(&gcm);
		if (!mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) &&
			!mbedtls_gcm_auth_decrypt(&gcm, length, bytes, NONCE_BYTES, (const uint8_t *)context, strlen(context),
				bytes + NONCE_BYTES + length, TAG_BYTES, bytes + NONCE_BYTES, out)) {
			out[length] = 0;
			plain_bytes = (int)length;
		}
		mbedtls_gcm_free(&gcm);
	}
	plat_free(bytes);
	return plain_bytes;
}

int nostr_event_tags(buffer *out, const nostr_keys *keys, int64_t created_at, uint32_t kind, const nostr_tag *tags,
	int tag_count, const char *content)
{
	secp256k1_context *context = curve();
	if (!context)
		return -1;
	char public_hex[65];
	hex_encode(public_hex, keys->public_key, 32);

	// The tags as JSON, written once: what is signed and what is sent must be the same bytes.
	size_t tags_size = 16;
	for (int i = 0; i < tag_count; i++)
		tags_size += 6 * (strlen(tags[i].name) + strlen(tags[i].value)) + 8;
	buffer list = { plat_alloc(tags_size), 0, tags_size - 1, 0 };
	if (!list.text)
		return -1;
	put(&list, "[");
	for (int i = 0; i < tag_count; i++) {
		put(&list, i ? ",[" : "[");
		put_json_string(&list, tags[i].name, strlen(tags[i].name));
		put(&list, ",");
		put_json_string(&list, tags[i].value, strlen(tags[i].value));
		put(&list, "]");
	}
	put(&list, "]");
	list.text[list.length] = 0;

	// What the id is the SHA-256 of: [0,pubkey,created_at,kind,tags,content].
	const size_t content_length = strlen(content);
	const size_t size = 6 * content_length + list.length + 256;
	buffer serial = { plat_alloc(size), 0, size, 0 };
	if (!serial.text) {
		plat_free(list.text);
		return -1;
	}
	put(&serial, "[0,\"");
	put(&serial, public_hex);
	put(&serial, "\",");
	put_number(&serial, created_at);
	put(&serial, ",");
	put_number(&serial, kind);
	put(&serial, ",");
	put(&serial, list.text);
	put(&serial, ",");
	put_json_string(&serial, content, content_length);
	put(&serial, "]");
	uint8_t id[32], signature[64], extra[32];
	int failed = serial.overflow || list.overflow;
	if (!failed)
		mbedtls_sha256((const uint8_t *)serial.text, serial.length, id, 0);
	plat_free(serial.text);
	secp256k1_keypair pair;
	plat_random(extra, sizeof extra);
	if (failed || !secp256k1_keypair_create(context, &pair, keys->secret) ||
		!secp256k1_schnorrsig_sign32(context, signature, id, &pair, extra)) {
		plat_free(list.text);
		return -1;
	}

	char id_hex[65], signature_hex[129];
	hex_encode(id_hex, id, 32);
	hex_encode(signature_hex, signature, 64);
	put(out, "[\"EVENT\",{\"id\":\"");
	put(out, id_hex);
	put(out, "\",\"pubkey\":\"");
	put(out, public_hex);
	put(out, "\",\"created_at\":");
	put_number(out, created_at);
	put(out, ",\"kind\":");
	put_number(out, kind);
	put(out, ",\"tags\":");
	put(out, list.text);
	put(out, ",\"content\":");
	put_json_string(out, content, content_length);
	put(out, ",\"sig\":\"");
	put(out, signature_hex);
	put(out, "\"}]");
	plat_free(list.text);
	return out->overflow ? -1 : 0;
}

int nostr_event_message(buffer *out, const nostr_keys *keys, int64_t created_at, uint32_t kind, const char *tag_name,
	const char *tag_value, const char *content)
{
	const nostr_tag tag = { tag_name, tag_value };
	return nostr_event_tags(out, keys, created_at, kind, &tag, 1, content);
}

int nostr_request_message(buffer *out, const char *subscription, uint32_t kind, char tag_name, const char *tag_value,
	int64_t since)
{
	const char tag[3] = { '#', tag_name, 0 };
	put(out, "[\"REQ\",");
	put_json_string(out, subscription, strlen(subscription));
	put(out, ",{\"kinds\":[");
	put_number(out, kind);
	put(out, "],");
	put_json_string(out, tag, 2);
	put(out, ":[");
	put_json_string(out, tag_value, strlen(tag_value));
	put(out, "],\"since\":");
	put_number(out, since);
	put(out, "}]");
	return out->overflow ? -1 : 0;
}
