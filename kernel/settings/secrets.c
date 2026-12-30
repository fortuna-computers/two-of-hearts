#include "settings/secrets.h"

#include <string.h>

#include "monocypher.h"
#include "platform.h"
#include "stored.h"

/* What it is, and its version. */
#define MAGIC "2hSecr01"
#define KEY_NAME "secrets-key"

enum { MAGIC_SIZE = 8, NONCE_SIZE = 24, SEAL_SIZE = 16, NONCE = MAGIC_SIZE, SEAL = NONCE + NONCE_SIZE };
_Static_assert(SEAL + SEAL_SIZE == SECRETS_HEADER_SIZE, "the header's size");

void secrets_encrypt(const uint8_t key[SECRETS_KEY_SIZE], const void *text, size_t size, uint8_t *file)
{
    memcpy(file, MAGIC, MAGIC_SIZE);
    random_bytes(file + NONCE, NONCE_SIZE);
    crypto_aead_lock(file + SECRETS_HEADER_SIZE, file + SEAL, key, file + NONCE, file, MAGIC_SIZE, text, size);
}

const char *secrets_decrypt(const uint8_t key[SECRETS_KEY_SIZE], const uint8_t *file, size_t size, void *text)
{
    if (size < SECRETS_HEADER_SIZE)
        return "the file is too short";
    if (memcmp(file, MAGIC, MAGIC_SIZE) != 0)
        return "it isn't a file of secrets, or is of another version";
    if (crypto_aead_unlock(text, file + SEAL, key, file + NONCE, file, MAGIC_SIZE, file + SECRETS_HEADER_SIZE,
                           size - SECRETS_HEADER_SIZE) != 0)
        return "the file is damaged, or was encrypted with another key";
    return NULL;
}

Error secrets_read_key(uint8_t key[SECRETS_KEY_SIZE])
{
    size_t got = 0;
    Error e = stored_get(KEY_NAME, key, SECRETS_KEY_SIZE, &got);

    if ((e == OK && got != SECRETS_KEY_SIZE) || (e == ERROR_BAD_REQUEST && got > SECRETS_KEY_SIZE))
        return ERROR_NVRAM_NO_VALUE;
    return e;
}

Error secrets_make_key(uint8_t key[SECRETS_KEY_SIZE])
{
    random_bytes(key, SECRETS_KEY_SIZE);
    return stored_set(KEY_NAME, key, SECRETS_KEY_SIZE);
}
