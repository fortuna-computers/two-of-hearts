/* The encryption of /settings/secrets, from bytes to bytes, and its key, which is in the NVRAM. It knows nothing of
 * files or values.
 * Full description: doc/internals/settings.md "The secrets" */
#ifndef SECRETS_H
#define SECRETS_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"

#define SECRETS_KEY_SIZE 32

/* What comes before the encrypted text: what the file is (8 bytes), the nonce (24) and the seal (16). */
#define SECRETS_HEADER_SIZE 48

/* file has room for the header and the text. Another file each time, also from the same text. */
void secrets_encrypt(const uint8_t key[SECRETS_KEY_SIZE], const void *text, size_t size, uint8_t *file);

/* NULL, or why it can't be decrypted, for the log; then nothing is written. text has room for the size without the
 * header, and can be the same memory: file + SECRETS_HEADER_SIZE. */
const char *secrets_decrypt(const uint8_t key[SECRETS_KEY_SIZE], const uint8_t *file, size_t size, void *text);

/* Who gets the key wipes it with crypto_wipe after its use. ERROR_NVRAM_NO_VALUE: there is none yet. After any other
 * error it may still be there. */
Error secrets_read_key(uint8_t key[SECRETS_KEY_SIZE]);

/* A new one, in the NVRAM when it returns. The old one is lost, with all that was encrypted with it. */
Error secrets_make_key(uint8_t key[SECRETS_KEY_SIZE]);

#endif
