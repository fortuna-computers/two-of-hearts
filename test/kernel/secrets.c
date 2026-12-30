/* The encryption of /settings/secrets: only bytes, without files or NVRAM. */
#include "settings/secrets.h"

#include "monocypher.h"
#include "test.h"

#define LARGE 100000
#define SMALL 20

static uint8_t key[SECRETS_KEY_SIZE], other_key[SECRETS_KEY_SIZE];

/* draft-irtf-cfrg-xchacha-03, A.3.1: what others get from the same bytes. */
static void test_known_example(void)
{
    static const char text[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
                               "future, sunscreen would be it.";
    static const uint8_t with[12] = { 0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7 };
    static const uint8_t expected[114] = {
        0xbd, 0x6d, 0x17, 0x9d, 0x3e, 0x83, 0xd4, 0x3b, 0x95, 0x76, 0x57, 0x94, 0x93, 0xc0, 0xe9, 0x39, 0x57, 0x2a, 0x17,
        0x00, 0x25, 0x2b, 0xfa, 0xcc, 0xbe, 0xd2, 0x90, 0x2c, 0x21, 0x39, 0x6c, 0xbb, 0x73, 0x1c, 0x7f, 0x1b, 0x0b, 0x4a,
        0xa6, 0x44, 0x0b, 0xf3, 0xa8, 0x2f, 0x4e, 0xda, 0x7e, 0x39, 0xae, 0x64, 0xc6, 0x70, 0x8c, 0x54, 0xc2, 0x16, 0xcb,
        0x96, 0xb7, 0x2e, 0x12, 0x13, 0xb4, 0x52, 0x2f, 0x8c, 0x9b, 0xa4, 0x0d, 0xb5, 0xd9, 0x45, 0xb1, 0x1b, 0x69, 0xb9,
        0x82, 0xc1, 0xbb, 0x9e, 0x3f, 0x3f, 0xac, 0x2b, 0xc3, 0x69, 0x48, 0x8f, 0x76, 0xb2, 0x38, 0x35, 0x65, 0xd3, 0xff,
        0xf9, 0x21, 0xf9, 0x66, 0x4c, 0x97, 0x63, 0x7d, 0xa9, 0x76, 0x88, 0x12, 0xf6, 0x15, 0xc6, 0x8b, 0x13, 0xb5, 0x2e,
    };
    static const uint8_t expected_seal[16] = { 0xc0, 0x87, 0x59, 0x24, 0xc1, 0xc7, 0x98, 0x79,
                                               0x47, 0xde, 0xaf, 0xd8, 0x78, 0x0a, 0xcf, 0x49 };
    uint8_t example_key[32], nonce[24], got[sizeof text - 1], seal[16];

    for (unsigned i = 0; i < sizeof example_key; i++)
        example_key[i] = (uint8_t)(0x80 + i);
    for (unsigned i = 0; i < sizeof nonce; i++)
        nonce[i] = (uint8_t)(0x40 + i);
    CHECK(sizeof got == sizeof expected);
    crypto_aead_lock(got, seal, example_key, nonce, with, sizeof with, (const uint8_t *)text, sizeof got);
    CHECK(memcmp(got, expected, sizeof got) == 0 && memcmp(seal, expected_seal, sizeof seal) == 0);
    CHECK(crypto_aead_unlock(got, seal, example_key, nonce, with, sizeof with, expected, sizeof got) == 0);
    CHECK(memcmp(got, text, sizeof got) == 0);
}

static void test_sizes(void)
{
    static const size_t sizes[] = { 0, 1, 4096, LARGE };
    uint8_t *text = mem_alloc(LARGE), *file = mem_alloc(SECRETS_HEADER_SIZE + LARGE), *got = mem_alloc(LARGE);

    CHECK(text && file && got);
    if (!text || !file || !got)
        test_end();
    for (size_t i = 0; i < LARGE; i++)
        text[i] = (uint8_t)(i * 7 + i / 256);
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        size_t size = sizes[i];

        secrets_encrypt(key, text, size, file);
        CHECK(memcmp(file, "2hSecr01", 8) == 0);
        CHECK(size < 4096 || memcmp(file + SECRETS_HEADER_SIZE, text, size) != 0);
        CHECK(!secrets_decrypt(key, file, SECRETS_HEADER_SIZE + size, got) && memcmp(got, text, size) == 0);
        /* In the same memory. */
        CHECK(!secrets_decrypt(key, file, SECRETS_HEADER_SIZE + size, file + SECRETS_HEADER_SIZE));
        CHECK(memcmp(file + SECRETS_HEADER_SIZE, text, size) == 0);
    }
    mem_free(text);
    mem_free(file);
    mem_free(got);
}

/* Is it refused, and nothing written? */
static bool is_refused(const uint8_t *with, const uint8_t *file, size_t size)
{
    static const char untouched[SMALL] = "untouched";
    char got[SMALL];

    memcpy(got, untouched, SMALL);
    return secrets_decrypt(with, file, size, got) && memcmp(got, untouched, SMALL) == 0;
}

static void test_changed(void)
{
    static const char text[SMALL + 1] = "password = \"hidden\"\n";
    uint8_t file[SECRETS_HEADER_SIZE + SMALL], again[sizeof file];
    char got[SMALL];

    secrets_encrypt(key, text, SMALL, file);
    for (size_t i = 0; i < sizeof file; i++) {
        file[i] ^= 1;
        CHECK(is_refused(key, file, sizeof file));
        file[i] ^= 1;
    }
    for (size_t size = 0; size < sizeof file; size++)
        CHECK(is_refused(key, file, size));
    CHECK(is_refused(other_key, file, sizeof file));
    CHECK(!secrets_decrypt(key, file, sizeof file, got) && memcmp(got, text, SMALL) == 0);

    /* The same text gives another file: another nonce, and so all that follows. */
    secrets_encrypt(key, text, SMALL, again);
    CHECK(memcmp(file + 8, again + 8, 24) != 0 && memcmp(file + 32, again + 32, 16) != 0);
    CHECK(memcmp(file + SECRETS_HEADER_SIZE, again + SECRETS_HEADER_SIZE, SMALL) != 0);
}

void kernel_main(void)
{
    random_bytes(key, sizeof key);
    memcpy(other_key, key, sizeof key);
    other_key[SECRETS_KEY_SIZE - 1] ^= 1;
    test_known_example();
    test_sizes();
    test_changed();
    test_end();
}
