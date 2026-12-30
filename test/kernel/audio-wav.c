/* The header of a WAV, good and bad, cut anywhere. */
#include "audio/wav.h"
#include "test.h"

#define NEVER SIZE_MAX /* it isn't wrong */

typedef struct {
    uint8_t bytes[600];
    size_t size;
} File;

static void add(File *f, const void *bytes, size_t size)
{
    memcpy(f->bytes + f->size, bytes, size);
    f->size += size;
}

static void add_number(File *f, uint32_t number, unsigned size)
{
    for (unsigned i = 0; i < size; i++)
        f->bytes[f->size++] = (uint8_t)(number >> 8 * i);
}

static void add_part(File *f, const char *name, uint32_t size)
{
    add(f, name, 4);
    add_number(f, size, 4);
}

static void add_start(File *f)
{
    add_part(f, "RIFF", 1234);
    add(f, "WAVE", 4);
}

static void add_format(File *f, uint32_t size, unsigned format, unsigned channels, unsigned rate,
                       unsigned bits)
{
    add_part(f, "fmt ", size);
    add_number(f, format, 2);
    add_number(f, channels, 2);
    add_number(f, rate, 4);
    add_number(f, rate * channels * bits / 8, 4);
    add_number(f, channels * bits / 8, 2);
    add_number(f, bits, 2);
}

static File usual(unsigned format, unsigned channels, unsigned rate, unsigned bits)
{
    File f = { 0 };

    add_start(&f);
    add_format(&f, 16, format, channels, rate, bits);
    add_part(&f, "data", 1000);
    return f;
}

/* In pieces of this many bytes. wrong_at: how many bytes there are when it is found to be wrong. */
static void check_cut(int line, const File *f, size_t cut, size_t wrong_at, WavReader *wav)
{
    size_t done = 0, taken = 0;
    WavStatus status = WAV_HEADER;

    wav_init(wav);
    while (done < f->size && status == WAV_HEADER) {
        size_t size = f->size - done < cut ? f->size - done : cut;

        status = wav_take(wav, f->bytes + done, size, &taken);
        done += taken;
        test_check(status != WAV_HEADER || taken == size, __FILE__, line, "all was taken");
    }
    test_check(status == (wrong_at == NEVER ? WAV_SAMPLES : WAV_WRONG), __FILE__, line, "status");
    test_check(done == (wrong_at == NEVER ? f->size : wrong_at), __FILE__, line, "where it ends");
    test_check(wav_take(wav, f->bytes, 1, &taken) == status && taken == 0, __FILE__, line,
               "it stays so");
}

static WavReader check_file(int line, const File *f, size_t wrong_at)
{
    WavReader wav;

    for (size_t cut = 1; cut <= f->size; cut++)
        check_cut(line, f, cut, wrong_at, &wav);
    return wav;
}

#define CHECK_GOOD(f, r, c, b, s)                                               \
    do {                                                                        \
        WavReader wav = check_file(__LINE__, f, NEVER);                         \
        CHECK(wav.rate == (r) && wav.channels == (c) && wav.bits == (b) && wav.size == (s)); \
    } while (0)
#define CHECK_WRONG(f, wrong_at) check_file(__LINE__, f, wrong_at)

static void test_good(void)
{
    static const unsigned rates[] = { 8000, 11025, 22050, 44100, 48000 };

    for (unsigned i = 0; i < 5; i++)
        for (unsigned channels = 1; channels <= 2; channels++)
            for (unsigned bits = 8; bits <= 16; bits += 8) {
                File f = usual(1, channels, rates[i], bits);
                CHECK_GOOD(&f, rates[i], channels, bits, 1000);
            }
}

static void test_other_parts(void)
{
    uint8_t noise[300];
    File f = { 0 };

    memset(noise, 'd', sizeof noise);
    add_start(&f);
    add_part(&f, "LIST", 300);
    add(&f, noise, 300);
    add_part(&f, "odd ", 3);
    add(&f, noise, 4); /* one more, so that the next is at an even place */
    add_part(&f, "none", 0);
    add_format(&f, 19, 1, 2, 44100, 16);
    add(&f, noise, 4);
    add_part(&f, "fact", 4);
    add(&f, noise, 4);
    add_part(&f, "data", UINT32_MAX);
    CHECK_GOOD(&f, 44100, 2, 16, UINT32_MAX);
}

static File extended(uint32_t size, unsigned real_format)
{
    File f = { 0 };

    add_start(&f);
    add_format(&f, size, 0xfffe, 2, 48000, 16);
    add_number(&f, 22, 2);
    add_number(&f, 16, 2);
    add_number(&f, 3, 4);
    add_number(&f, real_format, 2);
    add(&f, "\0\0\0\0\x10\0\x80\0\0\xaa\0\x38\x9b\x71", 14);
    add_part(&f, "data", 0);
    return f;
}

static void test_extended(void)
{
    File good = extended(40, 1), compressed = extended(40, 2), short_one = extended(18, 1);

    CHECK_GOOD(&good, 48000, 2, 16, 0);
    CHECK_WRONG(&compressed, 20 + 26);
    CHECK_WRONG(&short_one, 20 + 2);
}

static void check_replaced(int line, size_t at, const char *text)
{
    File f = usual(1, 1, 48000, 16);

    memcpy(f.bytes + at, text, 4);
    check_file(line, &f, at + 4);
}

static void test_wrong(void)
{
    File f;

    check_replaced(__LINE__, 0, "RIFX");
    check_replaced(__LINE__, 8, "AVI ");
#define WRONG(wrong_at, ...) f = usual(__VA_ARGS__), CHECK_WRONG(&f, wrong_at)
    WRONG(20 + 2, 0, 1, 48000, 16);
    WRONG(20 + 2, 3, 1, 48000, 16); /* fractions */
    WRONG(20 + 4, 1, 0, 48000, 16);
    WRONG(20 + 4, 1, 3, 48000, 16);
    WRONG(20 + 8, 1, 1, 7999, 16);
    WRONG(20 + 8, 1, 1, 48001, 16);
    WRONG(20 + 8, 1, 1, 0, 16);
    WRONG(20 + 16, 1, 1, 48000, 0);
    WRONG(20 + 16, 1, 1, 48000, 12);
    WRONG(20 + 16, 1, 1, 48000, 24);

    f = (File){ 0 }; /* without a format */
    add_start(&f);
    add_part(&f, "data", 100);
    CHECK_WRONG(&f, 20);
    f = (File){ 0 };
    add_start(&f);
    add_format(&f, 14, 1, 1, 48000, 16);
    CHECK_WRONG(&f, 20);
}

/* Whatever comes, it ends well: also with the beginning of a good one. */
static void test_random(void)
{
    uint8_t bytes[64];

    for (int i = 0; i < 2000; i++) {
        File f = usual(1, 2, 44100, 16);
        WavReader wav;
        size_t taken;

        random_bytes(bytes, sizeof bytes);
        f.bytes[bytes[0] % f.size] = bytes[1];
        wav_init(&wav);
        if (i % 2)
            wav_take(&wav, f.bytes, bytes[2] % f.size, &taken);
        for (int j = 0; j < 4; j++) {
            WavStatus status = wav_take(&wav, bytes, sizeof bytes, &taken);
            CHECK(taken <= sizeof bytes && (status != WAV_HEADER || taken == sizeof bytes));
        }
        if (wav_take(&wav, f.bytes, f.size, &taken) == WAV_SAMPLES)
            CHECK(wav.rate >= 8000 && wav.rate <= 48000 && (wav.bits == 8 || wav.bits == 16) &&
                  (wav.channels == 1 || wav.channels == 2));
    }
}

void kernel_main(void)
{
    test_good();
    test_other_parts();
    test_extended();
    test_wrong();
    test_random();
    test_end();
}
