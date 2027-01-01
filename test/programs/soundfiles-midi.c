/* midifile, by a program that uses soundfiles.1: test/kernel/soundfiles.c starts it, as soundfiles-wav. The songs that
 * need an exact answer are made here, with a tick of 1 ms; the real ones are in /rom/sounds. */
#include "soundfiles.h"
#include "soundfiles/midifile.h"

#define BAD ((MidiFile *)8)
#define PATH "/tmp/soundfiles.mid"
#define MESSAGES_MAX 2000

/* ---- Making songs ---- */

static void put_big(Blob *b, uint32_t value, int bytes)
{
    while (bytes--) {
        uint8_t byte = (uint8_t)(value >> 8 * bytes);

        put(b, &byte, 1);
    }
}

static Blob header(unsigned kind, unsigned tracks, unsigned division)
{
    Blob b = { 0 };

    put(&b, "MThd", 4);
    put_big(&b, 6, 4);
    put_big(&b, kind, 2);
    put_big(&b, tracks, 2);
    put_big(&b, division, 2);
    return b;
}

static void put_track(Blob *b, const void *events, size_t size)
{
    put(b, "MTrk", 4);
    put_big(b, (uint32_t)size, 4);
    put(b, events, size);
}

/* Its events as a constant text: each a time and what comes then. */
#define TRACK(b, events) put_track(b, events, sizeof events - 1)
#define END "\x00\xff\x2f\x00"

/* ---- Looking at what is given ---- */

typedef struct {
    uint32_t when_ms;
    const char *bytes;
    size_t size;
} Wanted;

#define AT(ms, text) { ms, text, sizeof text - 1 }

/* The next messages are these, and then it ends. */
static int gives(MidiFile *f, const Wanted *wanted, size_t count)
{
    MidiMessage m;

    for (size_t i = 0; i < count; i++) {
        NEED(midifile_next(f, &m) == OK && m.when_ms == wanted[i].when_ms && m.size == wanted[i].size);
        NEED(!memcmp(m.bytes, wanted[i].bytes, m.size));
    }
    for (int i = 0; i < 2; i++)
        NEED(midifile_next(f, &m) == ERROR_STREAM_END && !m.size);
    return 0;
}

#define GIVES(f, ...) \
    PASS(gives(f, (const Wanted[]){ __VA_ARGS__ }, sizeof((const Wanted[]){ __VA_ARGS__ }) / sizeof(Wanted)))

static MidiFile *open_blob(Blob b, MidiFileInfo *info)
{
    MidiFile *f = BAD;

    return midifile_open_memory(b.p, b.n, &f, info) == OK ? f : NULL;
}

/* Opens, has this many tracks and this length, and gives these. Frees the blob. */
static int plays(Blob b, int tracks, uint32_t length_ms, const Wanted *wanted, size_t count)
{
    MidiFileInfo info;
    MidiFile *f = open_blob(b, &info);

    NEED(f && info.tracks == tracks && info.length_ms == length_ms);
    PASS(gives(f, wanted, count));
    midifile_close(f);
    free(b.p);
    return 0;
}

#define PLAYS(b, tracks, length_ms, ...)                   \
    PASS(plays(b, tracks, length_ms, (const Wanted[]){ __VA_ARGS__ }, \
               sizeof((const Wanted[]){ __VA_ARGS__ }) / sizeof(Wanted)))

static int refused(Blob b)
{
    MidiFile *f = BAD;

    NEED(midifile_open_memory(b.p, b.n, &f, NULL) == ERROR_SOUND_FORMAT && !f);
    free(b.p);
    return 0;
}

/* ---- The tests ---- */

#define NOTE "\x00\x90\x3c\x50\x64\x80\x3c\x00" END

static int kinds(void)
{
    Blob b = header(0, 1, 500);
    TRACK(&b, NOTE);
    PLAYS(b, 1, 100, AT(0, "\x90\x3c\x50"), AT(100, "\x80\x3c\x00"));

    /* Together, the first track first. The end of the longest counts, also without a message there. */
    b = header(1, 2, 500);
    TRACK(&b, "\x0a\x90\x3c\x50\x0a\x80\x3c\x00" END);
    TRACK(&b, "\x05\xc1\x07\x05\x91\x3c\x50\x05\x81\x3c\x00\x81\x00\xff\x2f\x00");
    PLAYS(b, 2, 143, AT(5, "\xc1\x07"), AT(10, "\x90\x3c\x50"), AT(10, "\x91\x3c\x50"), AT(15, "\x81\x3c\x00"),
          AT(20, "\x80\x3c\x00"));

    /* The header says another number of tracks. Nothing after the end of a track counts. */
    b = header(1, 9, 500);
    TRACK(&b, NOTE "\x00\x90\x3c\x50");
    PLAYS(b, 1, 100, AT(0, "\x90\x3c\x50"), AT(100, "\x80\x3c\x00"));

    /* A longer header, parts that aren't known, and a few bytes at the end. */
    b = (Blob){ 0 };
    put(&b, "MThd\0\0\0\x08\0\x01\0\x02\x01\xf4zz", 16);
    put(&b, "XFIH\0\0\0\x03" "abc", 11);
    TRACK(&b, NOTE);
    put(&b, "XFKM\0\0\0\0", 8);
    TRACK(&b, "");
    put(&b, "MTr", 3);
    PLAYS(b, 2, 100, AT(0, "\x90\x3c\x50"), AT(100, "\x80\x3c\x00"));

    PASS(refused(header(1, 0, 500))); /* no tracks */
    const unsigned wrong[][2] = { { 2, 500 }, { 3, 500 }, { 0, 0 }, { 0, 0xe728 } }; /* the last: film frames */
    for (int i = 0; i < 4; i++) {
        b = header(wrong[i][0], 1, wrong[i][1]);
        TRACK(&b, NOTE);
        PASS(refused(b));
    }
    b = (Blob){ 0 };
    TRACK(&b, NOTE);
    PASS(refused(b));
    b = (Blob){ 0 };
    put(&b, "MThd\0\0\0\x05\0\x01\0\x02\x01\xf4", 14);
    TRACK(&b, NOTE);
    PASS(refused(b));
    b = header(0, 1, 500);
    b.p[4] = 0xff; /* the header is longer than the file */
    TRACK(&b, NOTE);
    PASS(refused(b));

    MidiFile *f = BAD;
    b = header(0, 1, 500);
    TRACK(&b, NOTE);
    for (size_t n = 0; n < 14 + 8; n++) {
        NEED(midifile_open_memory(b.p, n, &f, NULL) == ERROR_SOUND_FORMAT && !f);
        f = BAD;
    }
    free(b.p);
    NEED(midifile_open_memory(NULL, 0, &f, NULL) == ERROR_BAD_REQUEST && !f);
    midifile_close(NULL);
    return 0;
}

static int times(void)
{
    /* The tempo changes at 100 ticks, in another track than the notes, to half as fast, and back at 150. */
    Blob b = header(1, 2, 500);
    TRACK(&b, "\x64\xff\x51\x03\x0f\x42\x40\x32\xff\x51\x03\x07\xa1\x20" END);
    TRACK(&b, "\x32\x90\x3c\x50\x32\x80\x3c\x00\x32\x90\x3c\x50\x32\x80\x3c\x00" END);
    PLAYS(b, 2, 250, AT(50, "\x90\x3c\x50"), AT(100, "\x80\x3c\x00"), AT(200, "\x90\x3c\x50"),
          AT(250, "\x80\x3c\x00"));

    /* 10,000 events of 1 tick don't drift: 909,090 / 384 isn't whole. */
    Blob events = { 0 };
    MidiFileInfo info;
    MidiMessage m;
    put(&events, "\x00\xff\x51\x03\x0d\xdf\x22", 7);
    for (int i = 0; i < 10000; i++)
        put(&events, "\x01\xb0\x07\x50", 4);
    b = header(0, 1, 384);
    put_track(&b, events.p, events.n);
    MidiFile *f = open_blob(b, &info);
    NEED(f && info.length_ms == 10000ull * 909090 / 384 / 1000);
    for (uint64_t i = 1; i <= 10000; i++)
        NEED(midifile_next(f, &m) == OK && m.when_ms == i * 909090 / 384 / 1000);
    NEED(midifile_next(f, &m) == ERROR_STREAM_END);
    midifile_close(f);
    free(events.p);
    free(b.p);

    /* Times of 1 to 4 bytes; one of 5 is wrong, and the track ends. */
    b = header(0, 1, 500);
    TRACK(&b, "\x7f\xc0\x01\x81\x00\xc0\x02\x81\x80\x00\xc0\x03\x81\x80\x80\x00\xc0\x04\x80\x80\x80\x80\x00\xc0\x05");
    PLAYS(b, 1, 127 + 128 + 16384 + 2097152, AT(127, "\xc0\x01"), AT(255, "\xc0\x02"), AT(16639, "\xc0\x03"),
          AT(2113791, "\xc0\x04"));

    /* The largest times stop at the largest number. */
    b = header(0, 1, 1);
    TRACK(&b, "\x00\xff\x51\x03\xff\xff\xff\xff\xff\xff\x7f\xc0\x01\xff\xff\xff\x7f\xc0\x02" END);
    PLAYS(b, 1, UINT32_MAX, AT(UINT32_MAX, "\xc0\x01"), AT(UINT32_MAX, "\xc0\x02"));
    return 0;
}

/* Messages without their first byte. */
static int short_ones(void)
{
    Blob b = header(0, 1, 500);
    TRACK(&b, "\x00\x90\x3c\x50\x0a\x3c\x00" /* a note, and its end */
              "\x00\xff\x01\x01x\x00\x40\x50" /* after a text */
              "\x00\xf0\x03\x7e\x01\xf7\x00\x41\x50" /* after a message from F0 */
              "\x00\xf7\x01\x05\x00\x42\x50"
              "\x00\xc0\x05\x01\x06" END); /* and of 2 bytes */
    PLAYS(b, 1, 11, AT(0, "\x90\x3c\x50"), AT(10, "\x90\x3c\x00"), AT(10, "\x90\x40\x50"), AT(10, "\xf0\x7e\x01\xf7"),
          AT(10, "\x90\x41\x50"), AT(10, "\x90\x42\x50"), AT(10, "\xc0\x05"), AT(11, "\xc0\x06"));

    /* As the first of a track: that one ends, and what the other track had doesn't count for it. */
    b = header(1, 2, 500);
    TRACK(&b, NOTE);
    TRACK(&b, "\x32\x3c\x50\x00\x91\x3c\x50");
    PLAYS(b, 2, 100, AT(0, "\x90\x3c\x50"), AT(100, "\x80\x3c\x00"));

    /* Each kind, whole. */
    b = header(0, 1, 500);
    TRACK(&b, "\x00\x8f\x01\x02\x00\x9f\x01\x02\x00\xaf\x01\x02\x00\xbf\x01\x02\x00\xcf\x01\x00\xdf\x01\x00\xef\x01\x02");
    PLAYS(b, 1, 0, AT(0, "\x8f\x01\x02"), AT(0, "\x9f\x01\x02"), AT(0, "\xaf\x01\x02"), AT(0, "\xbf\x01\x02"),
          AT(0, "\xcf\x01"), AT(0, "\xdf\x01"), AT(0, "\xef\x01\x02"));
    return 0;
}

/* One from F0 of this many bytes in all, after which comes a note. */
static Blob exclusive(size_t size)
{
    Blob events = { 0 }, b = header(0, 1, 500);

    put(&events, "\x00\xf0", 2);
    put(&events, (uint8_t[]){ (uint8_t)(0x80 | (size - 1) >> 7), (uint8_t)((size - 1) & 127) }, 2);
    for (size_t i = 1; i < size - 1; i++)
        put(&events, (uint8_t[]){ (uint8_t)(i & 127) }, 1);
    put(&events, "\xf7\x00\x90\x3c\x50", 5);
    put_track(&b, events.p, events.n);
    free(events.p);
    return b;
}

static int exclusives(void)
{
    const size_t sizes[] = { 61, 255, 256, 257, 1000 }; /* the first is that of a program's own instrument */
    MidiMessage m;

    for (int s = 0; s < 5; s++) {
        Blob b = exclusive(sizes[s]);
        MidiFile *f = open_blob(b, NULL);

        NEED(f && midifile_next(f, &m) == OK);
        if (sizes[s] <= 256) {
            NEED(m.size == sizes[s] && m.bytes[0] == 0xf0 && m.bytes[m.size - 1] == 0xf7);
            for (size_t i = 1; i < m.size - 1; i++)
                NEED(m.bytes[i] == (i & 127));
            NEED(midifile_next(f, &m) == OK);
        }
        NEED(m.size == 3 && m.bytes[0] == 0x90 && midifile_next(f, &m) == ERROR_STREAM_END);
        midifile_close(f);
        free(b.p);
    }

    /* In pieces, and empty. */
    Blob b = header(0, 1, 500);
    TRACK(&b, "\x00\xf0\x02\x7e\x01\x05\xf7\x02\x02\xf7\x00\xf0\x00\x05\x90\x3c\x50");
    PLAYS(b, 1, 10, AT(10, "\x90\x3c\x50"));
    return 0;
}

/* The messages that are left with this channel, or from F0 with 15. -1: it didn't end as it should. */
static int count_left(MidiFile *f, int channel)
{
    MidiMessage m;
    Error e;
    int count = 0;

    while ((e = midifile_next(f, &m)) == OK)
        count += m.bytes[0] == 0xf0 ? channel == 15 : (m.bytes[0] & 15) == channel;
    return e == ERROR_STREAM_END ? count : -1;
}

static int cut_tracks(void)
{
    static const char events[] = "\x00\x90\x3c\x50" "\x05\xff\x01\x02xy" "\x05\x3c\x00" "\x00\xff\x51\x03\x0f\x42\x40"
                                 "\x81\x00\xf0\x03\x7e\x01\xf7" "\x05\xc0\x01" END;
    /* Where each message ends. */
    const size_t of_channel[] = { 4, 13, 30 }, from_f0 = 27;

    for (size_t n = 0; n < sizeof events; n++) {
        int wanted = 0;
        for (int i = 0; i < 3; i++)
            wanted += n >= of_channel[i];

        /* The track says its size: the other goes on. */
        Blob b = header(1, 2, 500);
        put_track(&b, events, n);
        TRACK(&b, "\x05\x91\x3c\x50\x82\x00\x3c\x00" END);
        MidiFile *f = open_blob(b, NULL);
        NEED(f && count_left(f, 0) == wanted);
        NEED(midifile_seek(f, 0) == OK && count_left(f, 1) == 2);
        NEED(midifile_seek(f, 0) == OK && count_left(f, 15) == (n >= from_f0));
        midifile_close(f);
        free(b.p);

        /* The file ends there. */
        b = header(1, 2, 500);
        TRACK(&b, "\x05\x91\x3c\x50\x82\x00\x3c\x00" END);
        put_track(&b, events, sizeof events - 1);
        b.n -= sizeof events - 1 - n;
        f = open_blob(b, NULL);
        NEED(f && count_left(f, 0) == wanted);
        NEED(midifile_seek(f, 0) == OK && count_left(f, 1) == 2);
        midifile_close(f);
        free(b.p);
    }

    /* What can't be there ends the track: a first byte from F1 on, and a byte of data with the top bit. */
    const char *wrong[] = { "\x05\xf1\x01\x00", "\x05\xf8\x01\x00", "\x05\x90\x3c\x90", "\x05\x90\xbc\x10" };
    for (int i = 0; i < 4; i++) {
        Blob b = header(1, 2, 500), track = { 0 };

        put(&track, "\x00\xc0\x01", 3);
        put(&track, wrong[i], 4);
        put(&track, "\x00\xc0\x02", 3);
        put_track(&b, track.p, track.n);
        free(track.p);
        TRACK(&b, "\x03\xc1\x01\x03\xc1\x02");
        PLAYS(b, 2, 6, AT(0, "\xc0\x01"), AT(3, "\xc1\x01"), AT(6, "\xc1\x02"));
    }
    return 0;
}

/* ---- The jump ---- */

#define RESET "\xf0\x7e\x7f\x09\x01\xf7"

static int jumps(void)
{
    /* One thing each 10 ms, in two channels, with a note from 5 on. */
    Blob b = header(0, 1, 500);
    TRACK(&b, "\x00\xb0\x07\x28"                          /* 0: volume */
              "\x05\x90\x3c\x50"                          /* 5 */
              "\x05\xb0\x00\x01"                          /* 10: bank */
              "\x0a\xc0\x05"                              /* 20: instrument */
              "\x0a\xb0\x00\x00"                          /* 30: a bank for the next one */
              "\x0a\xb3\x0b\x46\x00\xb3\x40\x7f"          /* 40: expression, pedal */
              "\x0a\xb3\x65\x00\x00\xb3\x64\x00"          /* 50: the choice of how far a bend goes */
              "\x0a\xb3\x06\x0c"                          /* 60: how far */
              "\x0a\xb3\x65\x7f\x00\xb3\x64\x7f"          /* 70: no choice */
              "\x0a\xb3\x06\x03\x00\xe3\x11\x22"          /* 80: which changes nothing; bend */
              "\x0a\xf0\x04\x7d\x01\x02\xf7\x00\xf0\x04\x7d\x01\x03\xf7" /* 90 */
              "\x0a\xb3\x79\x00"                          /* 100: expression, pedal and bend as at first */
              "\x0a\xf0\x05\x7e\x7f\x09\x01\xf7\x00\xb0\x07\x29" /* 110: all as at first; volume */
              "\x0a\x80\x3c\x00" END);                    /* 120 */
    MidiFile *f = open_blob(b, NULL);
    MidiMessage m;

/* Jumps, and the next messages are these, of which the last is the first after the jump. */
#define JUMP(ms, ...)                                                                              \
    do {                                                                                           \
        const Wanted wanted[] = { __VA_ARGS__ };                                                   \
                                                                                                   \
        NEED(midifile_seek(f, ms) == OK);                                                          \
        for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {                            \
            NEED(midifile_next(f, &m) == OK && m.when_ms == wanted[i].when_ms);                    \
            NEED(m.size == wanted[i].size && !memcmp(m.bytes, wanted[i].bytes, m.size));           \
        }                                                                                          \
    } while (0)
#define VOLUME(ms) AT(ms, "\xb0\x07\x28")
#define OF_0(ms) AT(ms, "\xb0\x00\x01"), AT(ms, "\xc0\x05"), AT(ms, "\xb0\x00\x00"), VOLUME(ms)
#define OF_3(ms) AT(ms, "\xb3\x0b\x46"), AT(ms, "\xb3\x40\x7f")
#define RANGE(ms) AT(ms, "\xb3\x65\x00"), AT(ms, "\xb3\x64\x00"), AT(ms, "\xb3\x06\x0c")
#define NO_CHOICE(ms) AT(ms, "\xb3\x65\x7f"), AT(ms, "\xb3\x64\x7f")

    NEED(f);
    JUMP(0, VOLUME(0), AT(5, "\x90\x3c\x50"));
    JUMP(1, VOLUME(1), AT(5, "\x90\x3c\x50"));
    JUMP(5, VOLUME(5), AT(5, "\x90\x3c\x50"), AT(10, "\xb0\x00\x01"), AT(20, "\xc0\x05"));
    JUMP(6, VOLUME(6), AT(10, "\xb0\x00\x01"));
    JUMP(20, AT(20, "\xb0\x00\x01"), VOLUME(20), AT(20, "\xc0\x05"));
    JUMP(25, AT(25, "\xb0\x00\x01"), AT(25, "\xc0\x05"), VOLUME(25), AT(30, "\xb0\x00\x00"));
    JUMP(35, OF_0(35), AT(40, "\xb3\x0b\x46"));
    JUMP(50, OF_0(50), OF_3(50), AT(50, "\xb3\x65\x00"));
    JUMP(55, OF_0(55), OF_3(55), AT(55, "\xb3\x65\x00"), AT(55, "\xb3\x64\x00"), AT(60, "\xb3\x06\x0c"));
    JUMP(65, OF_0(65), OF_3(65), RANGE(65), AT(70, "\xb3\x65\x7f"));
    JUMP(75, OF_0(75), OF_3(75), RANGE(75), NO_CHOICE(75), AT(80, "\xb3\x06\x03"));
    JUMP(85, OF_0(85), OF_3(85), RANGE(85), NO_CHOICE(85), AT(85, "\xe3\x11\x22"), AT(90, "\xf0\x7d\x01\x02\xf7"));
    JUMP(95, AT(95, "\xf0\x7d\x01\x02\xf7"), AT(95, "\xf0\x7d\x01\x03\xf7"), OF_0(95), OF_3(95), RANGE(95),
         NO_CHOICE(95), AT(95, "\xe3\x11\x22"), AT(100, "\xb3\x79\x00"));
    JUMP(105, AT(105, "\xf0\x7d\x01\x02\xf7"), AT(105, "\xf0\x7d\x01\x03\xf7"), OF_0(105), AT(105, "\xb3\x0b\x7f"),
         AT(105, "\xb3\x40\x00"), RANGE(105), NO_CHOICE(105), AT(105, "\xe3\x00\x40"), AT(110, RESET));
    JUMP(115, AT(115, RESET), AT(115, "\xb0\x07\x29"), AT(120, "\x80\x3c\x00"));
    NEED(midifile_next(f, &m) == ERROR_STREAM_END);

    /* A jump just to a message from F0, after others. */
    JUMP(90, OF_0(90), OF_3(90), RANGE(90), NO_CHOICE(90), AT(90, "\xe3\x11\x22"), AT(90, "\xf0\x7d\x01\x02\xf7"),
         AT(90, "\xf0\x7d\x01\x03\xf7"), AT(100, "\xb3\x79\x00"));

    /* Past the end, in the middle of what a jump gives, and back. */
    NEED(midifile_seek(f, 5000) == OK);
    GIVES(f, AT(5000, RESET), AT(5000, "\xb0\x07\x29"));
    NEED(midifile_seek(f, 5000) == OK && midifile_next(f, &m) == OK);
    JUMP(0, VOLUME(0), AT(5, "\x90\x3c\x50"), AT(10, "\xb0\x00\x01"));
    midifile_close(f);
    free(b.p);

    /* A parameter of a maker's isn't how far a bend goes. More messages from F0 than the list has at first. */
    Blob events = { 0 };
    put(&events, "\x00\xb0\x65\x00\x00\xb0\x64\x00\x00\xb0\x63\x01\x00\xb0\x06\x05", 16);
    for (uint8_t i = 0; i < 100; i++) {
        put(&events, "\x00\xf0\x03\x7d", 4);
        put(&events, &i, 1);
        put(&events, "\xf7", 1);
    }
    b = header(0, 1, 500);
    put_track(&b, events.p, events.n);
    free(events.p);
    f = open_blob(b, NULL);
    NEED(f && midifile_seek(f, 1) == OK);
    for (int i = 0; i < 100; i++)
        NEED(midifile_next(f, &m) == OK && m.when_ms == 1 && m.size == 4 && m.bytes[2] == i);
    GIVES(f, AT(1, "\xb0\x65\x7f"), AT(1, "\xb0\x64\x7f"));
    midifile_close(f);
    free(b.p);
    return 0;
}

/* ---- Real files ---- */

typedef struct {
    uint32_t when_ms;
    uint8_t bytes[3];
} Given;

static Given all[MESSAGES_MAX];

static int real_file(const char *path, uint32_t length_ms, size_t count)
{
    static int on[16][128];
    MidiFile *f = BAD;
    MidiFileInfo info;
    MidiMessage m;
    size_t got = 0;
    Error e;

    NEED(midifile_open(path, &f, &info) == OK && info.tracks == 3 && info.length_ms == length_ms);
    memset(on, 0, sizeof on);
    for (; (e = midifile_next(f, &m)) == OK; got++) {
        NEED(got < MESSAGES_MAX && m.size == 3 && (m.bytes[0] & 0xfe) == 0x90);
        NEED(m.bytes[1] < 128 && m.bytes[2] < 128 && m.when_ms <= length_ms);
        NEED(!got || m.when_ms >= all[got - 1].when_ms);
        all[got].when_ms = m.when_ms;
        memcpy(all[got].bytes, m.bytes, 3);

        int *key = &on[m.bytes[0] & 15][m.bytes[1]];
        *key += m.bytes[2] ? 1 : -1;
        NEED(*key >= 0);
    }
    NEED(e == ERROR_STREAM_END && got == count);
    for (int i = 0; i < 16 * 128; i++)
        NEED(!on[i / 128][i % 128]);

    /* From the middle, and from everywhere: the same as without the jump, since these files set nothing. */
    for (size_t i = 0; i <= 20; i++) {
        uint32_t ms = length_ms / 20 * (uint32_t)((i + 10) % 21);
        size_t next = 0;

        NEED(midifile_seek(f, ms) == OK);
        while (next < count && all[next].when_ms < ms)
            next++;
        for (; (e = midifile_next(f, &m)) == OK; next++)
            NEED(next < count && m.when_ms == all[next].when_ms && !memcmp(m.bytes, all[next].bytes, 3));
        NEED(e == ERROR_STREAM_END && next == count);
    }

    Stream *notes;
    size_t written;
    NEED(midifile_seek(f, 0) == OK && res2h_stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) == OK);
    while (midifile_next(f, &m) == OK)
        NEED(res2h_stream_write(notes, m.bytes, m.size, &written, 5000) == OK && written == m.size);
    NEED(res2h_stream_close(notes) == OK);
    midifile_close(f);
    return 0;
}

#define PRELUDE "/rom/sounds/bach-prelude.mid"
#define FUGUE "/rom/sounds/bach-fugue.mid"

static int real_files(void)
{
    PASS(real_file(PRELUDE, 140000, 268 + 830));
    PASS(real_file(FUGUE, 98181, 826 + 630));
    return 0;
}

static int files(void)
{
    MidiFile *f = BAD;
    MidiMessage m;
    Block *large;

    NEED(midifile_open("/tmp/nothing.mid", &f, NULL) == ERROR_FILE_NOT_FOUND && !f);
    f = BAD;
    NEED(midifile_open("/tmp", &f, NULL) != OK && !f);
    f = BAD;
    NEED(put_file(PATH, "", 0) == OK && midifile_open(PATH, &f, NULL) == ERROR_SOUND_FORMAT && !f);

    /* The file is closed after the open: what changes in it then doesn't matter. */
    Blob b = header(0, 1, 500);
    TRACK(&b, NOTE);
    NEED(put_file(PATH, b.p, b.n) == OK && midifile_open(PATH, &f, NULL) == OK);
    NEED(put_file(PATH, "x", 1) == OK);
    GIVES(f, AT(0, "\x90\x3c\x50"), AT(100, "\x80\x3c\x00"));
    midifile_close(f);

    /* 4 MB are read, and one byte more isn't. */
    f = BAD;
    NEED(put_file(PATH, b.p, b.n) == OK && res2h_block_open(PATH, OPEN_WRITE, &large) == OK);
    NEED(res2h_block_resize(large, (4 << 20) + 1) == OK);
    NEED(midifile_open(PATH, &f, NULL) == ERROR_FILE_TOO_BIG && !f);
    NEED(res2h_block_resize(large, 4 << 20) == OK && res2h_block_close(large) == OK);
    NEED(midifile_open(PATH, &f, NULL) == OK && midifile_next(f, &m) == OK);
    midifile_close(f);
    free(b.p);
    NEED(res2h_remove(PATH) == OK);
    return 0;
}

/* ---- Damaged files ---- */

static uint32_t random_number(void)
{
    static uint32_t state = 12345;

    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

/* Every message takes a byte of the file at least, and a jump adds at most 12 for each channel. */
static int read_damaged(MidiFile *f, size_t size)
{
    MidiMessage m;
    uint32_t last = 0;
    size_t count = 0;
    Error e;

    for (; (e = midifile_next(f, &m)) == OK; count++) {
        NEED(count < size + 16 * 12 && m.when_ms >= last && m.size >= 2 && m.size <= 256);
        NEED(m.bytes[0] >= 0x80 && m.bytes[0] <= 0xf0);
        last = m.when_ms;
    }
    NEED(e == ERROR_STREAM_END);
    return 0;
}

static int try_damaged(const uint8_t *data, size_t size)
{
    MidiFile *f = BAD;
    MidiFileInfo info;
    Error e = midifile_open_memory(data, size, &f, &info);

    if (e != OK) {
        NEED(e == ERROR_SOUND_FORMAT && !f);
        return 0;
    }
    PASS(read_damaged(f, size));
    NEED(midifile_seek(f, info.length_ms / 2) == OK);
    PASS(read_damaged(f, size));
    midifile_close(f);
    return 0;
}

static int damaged_file(const char *path)
{
    static uint8_t good[8192];
    size_t size = 0;
    Block *b;

    NEED(res2h_block_open(path, OPEN_READ, &b) == OK);
    NEED(res2h_block_read(b, 0, good, sizeof good, &size) == OK && size < sizeof good);
    NEED(res2h_block_close(b) == OK);

    /* In blocks of just that size, so that a read past the end shows in `make test-memory`. */
    for (int i = 0; i < 300; i++) {
        uint8_t *bad = malloc(size);

        NEED(bad);
        memcpy(bad, good, size);
        for (uint32_t changes = 1 + random_number() % 20; changes; changes--)
            bad[random_number() % size] = (uint8_t)random_number();
        PASS(try_damaged(bad, size));
        free(bad);
    }
    for (size_t i = 0; i < 200; i++) {
        size_t cut = size * i / 200;
        uint8_t *bad = malloc(cut ? cut : 1);

        NEED(bad);
        memcpy(bad, good, cut);
        PASS(try_damaged(bad, cut));
        free(bad);
    }
    return 0;
}

static int damaged(void)
{
    PASS(damaged_file(PRELUDE));
    PASS(damaged_file(FUGUE));
    return 0;
}

int main(int argc, char **argv)
{
    switch (argc > 1 ? argv[1][0] : 0) {
    case 'k': return kinds();
    case 't': return times();
    case 's': return short_ones();
    case 'x': return exclusives();
    case 'c': return cut_tracks();
    case 'j': return jumps();
    case 'r': return real_files();
    case 'F': return files();
    case 'd': return damaged();
    default: return fail(__LINE__);
    }
}
