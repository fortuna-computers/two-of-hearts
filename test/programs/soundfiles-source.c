/* What soundfiles.1 hides: source.c, and what wavfile does with an error of the file's stream, which no real file
 * gives on demand; and a jump of midifile without memory. So these files are compiled into this program, which doesn't
 * use the library, with a read and a realloc that fail when told. test/kernel/soundfiles.c starts it, as soundfiles-wav. */
#include "soundfiles.h"

static Error failing_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);
static void *failing_realloc(void *old, size_t size);

#define res2h_stream_read failing_read
#include "soundfiles/source.c"
#include "soundfiles/wavfile.c"
#undef res2h_stream_read
#define realloc failing_realloc
#include "soundfiles/midifile.c"
#undef realloc

#define PATH "/tmp/soundfiles-source.wav"

static size_t good_bytes = SIZE_MAX; /* what is read before the error */
static Error fails_with;

static Error failing_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    if (fails_with != OK && !good_bytes) {
        Error e = fails_with;

        fails_with = OK; /* only once */
        *got = 0;
        return e;
    }
    if (fails_with != OK && size > good_bytes)
        size = good_bytes;

    Error e = res2h_stream_read(stream, to, size, got, limit_ms);

    if (fails_with != OK)
        good_bytes -= *got;
    return e;
}

static bool no_memory;

static void *failing_realloc(void *old, size_t size)
{
    return no_memory ? NULL : realloc(old, size);
}

static void fail_after(size_t bytes, Error e)
{
    good_bytes = bytes;
    fails_with = e;
}

static int errors(void)
{
    static int16_t in[3000], out[3000];
    WavFile *w;
    size_t got = 0;

    for (int i = 0; i < 3000; i++)
        in[i] = (int16_t)i;
    Blob b = make(pcm(1, 16, 8000), in, sizeof in, sizeof in);
    NEED(put_file(PATH, b.p, b.n) == OK);

    /* In the header. */
    fail_after(8, ERROR_DISK_DAMAGED);
    NEED(wavfile_open(PATH, &w, NULL) == ERROR_DISK_DAMAGED && !w);

    /* An interruption goes on with the rest. */
    NEED(wavfile_open(PATH, &w, NULL) == OK);
    fail_after(100, ERROR_INTERRUPTED);
    NEED(wavfile_read(w, out, 3000, &got) == OK && got == 3000 && !memcmp(out, in, sizeof in));
    NEED(fails_with == OK);

    /* What came before an error is given, and the error with the next read. Then it goes on. */
    NEED(wavfile_seek(w, 0) == OK);
    fail_after(201, ERROR_DISK_DAMAGED);
    NEED(wavfile_read(w, out, 3000, &got) == OK && got == 100 && !memcmp(out, in, 200));
    NEED(wavfile_tell(w) == 100);
    NEED(wavfile_read(w, out, 3000, &got) == ERROR_DISK_DAMAGED && got == 0);
    NEED(wavfile_read(w, out, 10, &got) == OK && got == 10 && !memcmp(out, in + 100, 20));

    /* With nothing before it, it comes at once. */
    fail_after(0, ERROR_DISK_DAMAGED);
    NEED(wavfile_read(w, out, 10, &got) == ERROR_DISK_DAMAGED && got == 0);
    NEED(wavfile_read(w, out, 10, &got) == OK && got == 10 && !memcmp(out, in + 110, 20));

    /* A seek forgets it. */
    fail_after(20, ERROR_DISK_DAMAGED);
    NEED(wavfile_read(w, out, 3000, &got) == OK && got == 10);
    NEED(wavfile_seek(w, 5) == OK && wavfile_read(w, out, 10, &got) == OK && out[0] == 5);
    wavfile_close(w);
    free(b.p);
    return 0;
}

/* The whole source in memory. */
static int load(void)
{
    static const char text[] = "the whole of it";
    Source s;
    uint8_t *all = NULL;
    size_t size = 0;

    NEED(put_file(PATH, text, sizeof text) == OK);
    NEED(source_open(&s, PATH) == OK && s.size == sizeof text);
    NEED(source_load(&s, sizeof text, &all, &size) == OK && size == sizeof text && !memcmp(all, text, size));
    NEED(!s.file);
    free(all);
    NEED(source_open(&s, PATH) == OK);
    NEED(source_load(&s, sizeof text - 1, &all, &size) == ERROR_FILE_TOO_BIG && !all && !size && !s.file);
    NEED(source_open(&s, PATH) == OK);
    fail_after(3, ERROR_DISK_DAMAGED);
    NEED(source_load(&s, 100, &all, &size) == ERROR_DISK_DAMAGED && !all && !size && !s.file);

    source_open_memory(&s, text, sizeof text);
    NEED(source_load(&s, 100, &all, &size) == OK && size == sizeof text && !memcmp(all, text, size));
    free(all);
    source_open_memory(&s, text, 0);
    NEED(source_load(&s, 100, &all, &size) == OK && !size);
    free(all);
    source_close(&s);

    Database *folder;
    NEED(res2h_db_open("/tmp", OPEN_WRITE, &folder, NULL, 0) == OK);
    NEED(res2h_db_remove(folder, "soundfiles-source.wav") == OK && res2h_db_close(folder) == OK);
    return 0;
}

/* A jump without memory for its list: the song is at its start, and the next jump works. */
static int jump(void)
{
    /* At 0 and 1 ms a message from F0, at 2 ms an instrument. */
    static const uint8_t song[] = "MThd\0\0\0\6\0\0\0\1\1\xf4MTrk\0\0\0\x0f"
                                  "\0\xf0\2\x7d\xf7" "\1\xf0\3\x7d\1\xf7" "\1\xc0\5";
    MidiFile *f;
    MidiMessage m;

    NEED(midifile_open_memory(song, sizeof song - 1, &f, NULL) == OK);
    for (int i = 0; i < 2; i++)
        NEED(midifile_next(f, &m) == OK);
    no_memory = true;
    NEED(midifile_seek(f, 2) == ERROR_NO_MEMORY);
    no_memory = false;
    for (uint32_t i = 0; i < 3; i++)
        NEED(midifile_next(f, &m) == OK && m.when_ms == i);
    NEED(midifile_next(f, &m) == ERROR_STREAM_END);

    const size_t sizes[] = { 3, 4, 2 };
    NEED(midifile_seek(f, 2) == OK);
    for (int i = 0; i < 3; i++)
        NEED(midifile_next(f, &m) == OK && m.when_ms == 2 && m.size == sizes[i]);
    NEED(midifile_next(f, &m) == ERROR_STREAM_END);
    midifile_close(f);
    return 0;
}

int main(int argc, char **argv)
{
    switch (argc > 1 ? argv[1][0] : 0) {
    case 'e': return errors();
    case 'l': return load();
    case 'j': return jump();
    case 'w':
        LOG("waiting");
        sleep_ms(300);
        return 0;
    default: return fail(__LINE__);
    }
}
