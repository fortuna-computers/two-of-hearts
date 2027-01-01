/* The program play, /rom/bin/play, in the emulator: what is heard, in a speaker whose pieces end at the normal pace, since
 * play counts with the clock; the keys and the line with the time, in a pty; and its messages. What it calculates:
 * test/pc/play-text.c. With real files, on both: test/user/play.py. */
#define SAMPLES_MAX (48000 * 20)
#include "audio-driver.h"
#include "driver.h"
#include "instrument.h"
#include "part.h"
#include "platform_limits.h"
#include "process/process_internal.h"
#include "program-tests.h"
#include "stream.h"

#define MS (RATE / 1000)
#define PTY "/shared/pty1"
#define OUTPUT "/tmp/output"
#define ERRORS "/tmp/error"
#define RIGHT "\033[C"
#define LEFT "\033[D"
#define ARGS_MOST 24
#define LOUD 1000 /* a sample of what these files play */

/* All of it: thread_sleep alone may end early. */
static void wait_ms(unsigned ms)
{
    for (uint64_t end_us = time_now_us() + ms * 1000u, now; (now = time_now_us()) < end_us;)
        thread_sleep((uint32_t)((end_us - now) / 1000 + 1));
}

/* ---- The speaker, at the normal pace ---- */

/* One piece, also if the kernel gave none: then it is silence. So what was heard has the real times. */
static void play_piece(void)
{
    lock(&speaker_lock);
    if (held > 0) {
        end_piece(speaker, true);
    } else if (speaker_plays) {
        for (unsigned i = 0; i < PIECE && heard < SAMPLES_MAX; i++)
            samples[heard++] = 0;
    }
    unlock(&speaker_lock);
}

static bool has_piece(void)
{
    lock(&speaker_lock);
    bool has = held > 0;
    unlock(&speaker_lock);
    return has;
}

static void play_pieces(void *arg)
{
    const unsigned piece_us = PIECE * 1000000 / RATE;
    uint64_t next_us = time_now_us();

    (void)arg;
    for (;; thread_sleep(1)) {
        uint64_t now = time_now_us();

        if (!is_playing())
            next_us = now + piece_us;
        for (; now >= next_us; next_us += piece_us) {
            /* Late, on a busy PC: the kernel may need a moment to give more. */
            for (int i = 0; i < 3 && !has_piece(); i++)
                thread_sleep(1);
            play_piece();
        }
    }
}

static unsigned heard_now(void)
{
    lock(&speaker_lock);
    unsigned count = heard;
    unlock(&speaker_lock);
    return count;
}

/* Until what was written has been heard, also the notes that fade. */
static void wait_silence(void)
{
    PartValue value;
    ValueData data = { 0 };

    CHECK(part_value_find(part_find("audio"), "notes", &value));
    WAIT_SOON(part_value_read(&value, &data) == OK && data.unsigned_number == 0);
    wait_ms(60);
}

static bool is_loud(unsigned ms)
{
    return loudest(ms * MS, (ms + 1) * MS) > LOUD;
}

/* Of `count` samples from `from` on. */
static double pitch(unsigned from, unsigned count)
{
    if (from > heard_now() || count > heard_now() - from) { /* no sound was found */
        CHECK(false);
        return 0;
    }
    lock(&speaker_lock);
    samples += from;
    double hz = frequency(count);
    samples -= from;
    unlock(&speaker_lock);
    return hz;
}

/* The sounds that were heard, one after the other: where each begins and ends, in ms. A shorter silence than
 * SILENCE_MS is part of a sound: on a busy PC the kernel gives a piece too late now and then. */
#define SILENCE_MS 20
typedef struct {
    unsigned from, to;
} Sound;
static Sound sounds[64];

static unsigned find_sounds(void)
{
    unsigned count = 0, all = heard_now() / MS, silent = SILENCE_MS;

    for (unsigned ms = 0; ms < all; ms++) {
        if (!is_loud(ms)) {
            silent++;
            continue;
        }
        if (silent >= SILENCE_MS && count < 64)
            sounds[count++].from = ms;
        sounds[count - 1].to = ms + 1;
        silent = 0;
    }
    return count;
}

static void log_sounds(void)
{
    unsigned count = find_sounds();

    for (unsigned i = 0; i < count; i++)
        log_info("test", "a sound from %u to %u ms", sounds[i].from, sounds[i].to);
}

static double pitch_of(const Sound *s)
{
    return pitch((s->from + 5) * MS, (s->to - s->from - 10) * MS);
}

static bool is_within(unsigned value, unsigned expected, unsigned most)
{
    bool good = value + most >= expected && value <= expected + most;

    if (!good)
        log_error("test", "%u, not %u", value, expected);
    return good;
}

/* ---- Files ---- */

static uint8_t *file;
static size_t file_size;

static void add(const void *bytes, size_t size)
{
    memcpy(file + file_size, bytes, size);
    file_size += size;
}

static void add_bytes(const char *text, size_t size) { add(text, size); }

static void add_number(uint32_t number, int size) /* the low byte first */
{
    for (int i = 0; i < size; i++)
        file[file_size++] = (uint8_t)(number >> 8 * i);
}

static void begin_wav(uint32_t rate, uint32_t frames)
{
    file_size = 0;
    add_bytes("RIFF", 4);
    add_number(36 + frames * 2, 4);
    add_bytes("WAVEfmt ", 8);
    add_number(16, 4);
    add_number(1, 2);
    add_number(1, 2);
    add_number(rate, 4);
    add_number(rate * 2, 4);
    add_number(2, 2);
    add_number(16, 2);
    add_bytes("data", 4);
    add_number(frames * 2, 4);
}

static void put_tone(const char *path, int hz, unsigned ms)
{
    begin_wav(RATE, ms * MS);
    for (unsigned i = 0; i < ms * MS; i++)
        add_number((uint32_t)(int32_t)(8000 * sine((double)hz * i / RATE)), 2);
    put(path, file, file_size);
}

#define STEPS "/tmp/steps.wav"
#define STEPS_SECONDS 20
#define STEPS_RATE 16000

/* Each second has its own pitch. */
static int hz_of_second(unsigned second) { return 400 + 50 * (int)second; }

static void put_steps(void)
{
    begin_wav(STEPS_RATE, STEPS_SECONDS * STEPS_RATE);
    for (unsigned i = 0; i < STEPS_SECONDS * STEPS_RATE; i++)
        add_number((uint32_t)(int32_t)(8000 * sine((double)hz_of_second(i / STEPS_RATE) * i / STEPS_RATE)), 2);
    put(STEPS, file, file_size);
}

/* The second of `steps` that was heard last. */
static int second_heard(void)
{
    unsigned now = heard_now();
    double hz = pitch(now - 50 * MS, 50 * MS);

    return (int)((hz - 400) / 50 + 0.5);
}

#define SONG "/tmp/song.mid"
#define NOTES 24
#define NOTE_EVERY 500
#define NOTE_MS 200

static int key_of_note(unsigned n) { return 60 + (int)n; }
static double hz_of_note(unsigned n) { return 440 * power_of_2((key_of_note(n) - 69) / 12.0); }

static void add_big(uint32_t number, int size) /* the high byte first */
{
    for (int i = size - 1; i >= 0; i--)
        file[file_size++] = (uint8_t)(number >> 8 * i);
}

static void add_wait(unsigned ms)
{
    if (ms >= 128)
        file[file_size++] = (uint8_t)(0x80 | ms >> 7);
    file[file_size++] = ms & 127;
}

/* A note every half second, of 200 ms, each a semitone higher, with an instrument of the song's own: a pure sine, which
 * begins and ends at once. A unit is 1 ms. */
static void put_song(void)
{
    uint8_t own[MIDI_INSTRUMENT_SIZE];
    Instrument instrument = pure();
    size_t start;

    instrument_to_midi(MIDI_INSTRUMENT, 5, &instrument, own);
    file_size = 0;
    add_bytes("MThd\0\0\0\6\0\0\0\1\3\xe8MTrk", 18);
    start = file_size;
    file_size += 4;
    add_bytes("\0\xff\x51\3\x0f\x42\x40", 7);
    add_bytes("\0\xf0", 2);
    add_wait(sizeof own - 1);
    add(own + 1, sizeof own - 1);
    add_bytes("\0\xc0\5", 3);
    for (unsigned n = 0; n < NOTES; n++) {
        add_wait(n == 0 ? 0 : NOTE_EVERY - NOTE_MS);
        add((uint8_t[]){ 0x90, (uint8_t)key_of_note(n), 127 }, 3);
        add_wait(NOTE_MS);
        add((uint8_t[]){ 0x80, (uint8_t)key_of_note(n), 0 }, 3);
    }
    add_wait(NOTE_EVERY - NOTE_MS);
    add_bytes("\xff\x2f\0", 3);

    size_t end = file_size;

    file_size = start;
    add_big((uint32_t)(end - start - 4), 4);
    put(SONG, file, end);
}

static const char *text_of(const char *path)
{
    static char text[2048];
    size_t got = 0;
    Block *block;

    CHECK(block_open(path, OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0, text, sizeof text - 1, &got) == OK && block_close(block) == OK);
    text[got] = '\0';
    return text;
}

static void check_file(int line, const char *path, const char *wanted)
{
    const char *text = text_of(path);

    test_check(strcmp(text, wanted) == 0, __FILE__, line, path);
    if (strcmp(text, wanted) != 0)
        log_error("test", "%s has \"%s\", not \"%s\"", path, text, wanted);
}

#define CHECK_OUTPUT(wanted) check_file(__LINE__, OUTPUT, wanted)
#define CHECK_ERRORS(wanted) check_file(__LINE__, ERRORS, wanted)

/* ---- The program ---- */

typedef struct {
    Started starter;
    int number;
} Play;

static int find_play(void)
{
    ProcessInfo list[16];
    size_t count = processes_list(list, 16);

    for (size_t i = 0; i < count && i < 16; i++)
        if (strcmp(list[i].name, "play") == 0)
            return list[i].number;
    return 0;
}

/* args: those of play, ending with NULL. */
static void start(Play *p, const char *terminal, const char *input, const char *output, const char **args)
{
    const char *all[ARGS_MOST] = { program_name, terminal, input, output, ERRORS, "play" };
    int count = 6;

    while (*args && count < ARGS_MOST - 1)
        all[count++] = *args++;
    put(OUTPUT, "", 0);
    put(ERRORS, "", 0);
    listen_again();
    *p = (Play){ 0 };
    CodeStatus status = process_start_file(program_name, program, program_size, &(ProcessArguments){ .args = all },
                                           on_end, &p->starter, &p->starter.number);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
    WAIT_SOON((p->number = find_play()) || atomic_load(&p->starter.ended));
}

#define ARGS(...) (const char *[]){ __VA_ARGS__, NULL }

static void check_end(int line, Play *p, int result)
{
    wait_end(&p->starter);
    test_check(p->starter.end.reason == PROCESS_FINISHED && p->starter.end.result == result, __FILE__, line, "the result");
    if (p->starter.end.result != result)
        log_error("test", "the result is %d", p->starter.end.result);
    wait_programs(0);
}

#define CHECK_END(p, result) check_end(__LINE__, p, result)

static void play_without_terminal(int line, const char **args, int result)
{
    Play p;

    start(&p, "", "/dev/null", OUTPUT, args);
    check_end(line, &p, result);
    wait_silence();
}

/* ---- The terminal ---- */

static Stream *typed, *screen;
static char seen[8192]; /* all that came to the screen */
static size_t seen_size;

static void create_pty(void)
{
    Database *shared = open_db("/shared", OPEN_WRITE);

    CHECK(db_set_empty(shared, "pty1", DB_OBJECT) == OK && db_set_text(shared, "pty1/type", "pty") == OK);
    CHECK(db_set_int(shared, "pty1/columns", 80) == OK && db_set_int(shared, "pty1/rows", 25) == OK);
    CHECK(db_close(shared) == OK);
}

static void open_pty(const char *folder)
{
    char path[60];

    snprintf(path, sizeof path, "%s/input", folder);
    CHECK(stream_open(path, OPEN_WRITE, &typed, 0) == OK);
    snprintf(path, sizeof path, "%s/output", folder);
    CHECK(stream_open(path, OPEN_READ, &screen, 0) == OK);
    if (!typed || !screen)
        test_end();
    seen_size = 0;
}

static void close_pty(void)
{
    CHECK(stream_close(typed) == OK && stream_close(screen) == OK);
}

static void remove_pty(void)
{
    close_pty();
    CHECK(update("/shared", (DbChange[]){ { .action = DB_REMOVE, .key = "pty1" }, { 0 } }) == OK);
}

static void set_settings(bool lines, bool echo)
{
    Database *db = open_db(PTY "/settings", OPEN_WRITE);

    CHECK(db_set_bool(db, "lines", lines) == OK && db_set_bool(db, "echo", echo) == OK && db_close(db) == OK);
}

static bool settings_are(bool lines, bool echo)
{
    Database *db = open_db(PTY "/settings", OPEN_READ);
    bool lines_now, echo_now;

    CHECK(db_get_bool(db, "lines", &lines_now) == OK && db_get_bool(db, "echo", &echo_now) == OK);
    CHECK(db_close(db) == OK);
    return lines_now == lines && echo_now == echo;
}

static void type(const char *keys)
{
    CHECK(stream_write(typed, keys, strlen(keys), NULL, 0) == OK);
}

static const char *look(void)
{
    size_t got;

    while (seen_size < sizeof seen - 1 &&
           stream_read(screen, seen + seen_size, sizeof seen - 1 - seen_size, &got, 0) == OK)
        seen_size += got;
    seen[seen_size] = '\0';
    return seen;
}

/* Whether this came after the last call that found its text. */
static bool saw(const char *text)
{
    static size_t from;
    const char *found;

    if (seen_size == 0)
        from = 0;
    look();
    if (!(found = strstr(seen + from, text)))
        return false;
    from = (size_t)(found - seen) + strlen(text);
    return true;
}

static void wait_screen(int line, const char *text)
{
    bool found = false;

    WAIT_SOON((found = saw(text)));
    test_check(found, __FILE__, line, text);
    if (!found)
        log_error("test", "the screen has \"%s\"", seen);
}

#define WAIT_SCREEN(text) wait_screen(__LINE__, text)

/* The second of the last line with the time. */
static int second_shown(void)
{
    int minutes = 0, second = -1;

    look();
    for (const char *at = seen; (at = strchr(at, '\r')); at++)
        if (at[1] >= '0' && at[1] <= '9') {
            minutes = at[1] - '0';
            second = (at[3] - '0') * 10 + at[4] - '0';
        }
    return minutes * 60 + second;
}

static void start_in_pty(Play *p, const char **args)
{
    start(p, PTY, PTY "/input", PTY "/output", args);
}

/* What is heard is what the line with the time says. */
static void check_place(int line, int least, int most)
{
    int heard_second = second_heard(), shown = second_shown();
    bool good = heard_second >= least && heard_second <= most && shown >= heard_second - 1 && shown <= heard_second + 1;

    test_check(good, __FILE__, line, "the place");
    if (!good)
        log_error("test", "heard second %d, shown %d, not %d to %d", heard_second, shown, least, most);
}

#define CHECK_PLACE(least, most) check_place(__LINE__, least, most)

/* ---- Samples ---- */

/* One sound of 300 ms without a hole. */
static bool is_whole(void)
{
    if (find_sounds() != 1 || sounds[0].to - sounds[0].from > 302)
        return false;
    for (unsigned ms = sounds[0].from; ms < sounds[0].to; ms++)
        if (!is_loud(ms))
            return false;
    return true;
}

static void test_tone(void)
{
    put_tone("/tmp/a.wav", 500, 300);
    play_without_terminal(__LINE__, ARGS("/tmp/a.wav"), 0);
    /* A hole that a busy PC makes isn't there each time. One that play makes, by writing too little at first, is. */
    for (int i = 0; i < 4 && !is_whole(); i++)
        play_without_terminal(__LINE__, ARGS("/tmp/a.wav"), 0);
    CHECK(is_whole());
    CHECK_OUTPUT("/tmp/a.wav: 48000 Hz, 16-bit, mono, 0:00\n");
    CHECK_ERRORS("");
    CHECK(find_sounds() == 1 && is_within(sounds[0].to - sounds[0].from, 300, 3));
    CHECK(near(pitch_of(&sounds[0]), 500, 0.01));

    play_without_terminal(__LINE__, ARGS("-q", "a.wav", "/tmp/a.wav"), 1); /* from the folder /, where it isn't */
    CHECK_OUTPUT("");
    CHECK_ERRORS("play: a.wav: no such file or folder\n");
    CHECK(find_sounds() == 1);
}

static void test_in_order(void)
{
    const char *many[13];

    put_tone("/tmp/a.wav", 500, 100);
    put_tone("/tmp/b.wav", 900, 100);
    play_without_terminal(__LINE__, ARGS("/tmp/a.wav", "/tmp/b.wav"), 0);

    unsigned count = find_sounds(), last = count == 2 ? sounds[1].to : count == 1 ? sounds[0].to : 0;
    unsigned first = sounds[0].from;

    /* Never over each other: the two take their whole time, and each is pure. */
    CHECK(count >= 1 && last - first >= 198);
    CHECK(near(pitch((first + 10) * MS, 80 * MS), 500, 0.01));
    CHECK(near(pitch((last - 90) * MS, 80 * MS), 900, 0.01));

    /* More of them than there are streams. */
    put_tone("/tmp/c.wav", 500, 10);
    for (int i = 0; i < 12; i++)
        many[i] = "/tmp/c.wav";
    many[12] = NULL;
    play_without_terminal(__LINE__, many, 0);
    CHECK_ERRORS("");
}

static void test_pause(void)
{
    Play p;

    put_tone("/tmp/a.wav", 500, 2500);
    create_pty();
    open_pty(PTY);
    start_in_pty(&p, ARGS("/tmp/a.wav"));
    WAIT_SCREEN("/tmp/a.wav: 48000 Hz, 16-bit, mono, 0:02\r\n");
    WAIT_SCREEN("\r0:01 / 0:02         ");
    type(" ");
    WAIT_SCREEN("\r0:01 / 0:02 [paused]");
    wait_ms(400);

    unsigned silent = heard_now();

    wait_ms(300);
    CHECK(loudest(silent, heard_now()) == 0);
    CHECK(!saw("\r")); /* the time stands still */
    type(" ");
    WAIT_SCREEN("\r0:01 / 0:02         ");
    CHECK_END(&p, 0);
    wait_silence();
    CHECK(strcmp(look() + seen_size - 2, "\r\n") == 0);

    /* Nothing was lost. */
    unsigned count = find_sounds(), all = 0;

    for (unsigned i = 0; i < count; i++)
        all += sounds[i].to - sounds[i].from;
    CHECK(count == 2 && is_within(all, 2500, 25));
    remove_pty();
}

static void test_jumps(void)
{
    Play p;

    put_tone("/tmp/a.wav", 300, 100);
    create_pty();
    open_pty(PTY);
    start_in_pty(&p, ARGS(STEPS, "/tmp/a.wav"));
    WAIT_SCREEN("\r0:01 /");
    wait_ms(200);
    CHECK_PLACE(1, 2);
    type(RIGHT);
    WAIT_SCREEN("\r0:06 /");
    wait_ms(400);
    CHECK_PLACE(6, 7);
    type(LEFT LEFT LEFT); /* to the start, and not before it */
    WAIT_SCREEN("\r0:00 /");
    wait_ms(400);
    CHECK_PLACE(0, 1);

    /* In a pause it stays in the pause. */
    type(" " RIGHT RIGHT);
    WAIT_SCREEN("\r0:10 / 0:20 [paused]");
    wait_ms(300);
    unsigned before = heard_now();
    wait_ms(200);
    CHECK(loudest(before, heard_now()) == 0);
    type(" ");
    wait_ms(400);
    CHECK_PLACE(10, 11);

    /* Past the end is the next file. */
    type(RIGHT RIGHT RIGHT);
    WAIT_SCREEN("/tmp/a.wav: ");
    CHECK_END(&p, 0);
    remove_pty();
    wait_silence();
}

/* ---- Notes ---- */

/* The notes that were heard are from `first` on, each at its time. */
static void check_notes(int line, unsigned count, unsigned first)
{
    for (unsigned i = 0; i < count; i++) {
        test_check(near(pitch_of(&sounds[i]), hz_of_note(first + i), 0.01), __FILE__, line, "a note's pitch");
        test_check(is_within(sounds[i].from - sounds[0].from, i * NOTE_EVERY, 20), __FILE__, line, "a note's time");
        test_check(is_within(sounds[i].to - sounds[i].from, NOTE_MS, 20), __FILE__, line, "a note's length");
    }
}

/* Until so many sounds have begun and ended. */
static void wait_sounds(unsigned count)
{
    WAIT_SOON(find_sounds() >= count && !is_loud(heard_now() / MS - 1));
}

static void test_notes(void)
{
    Play p;

    create_pty();
    open_pty(PTY);
    start_in_pty(&p, ARGS(SONG));
    WAIT_SCREEN(SONG ": MIDI, 1 track, 0:12\r\n");
    WAIT_SCREEN("\r0:01 / 0:12 ");
    wait_sounds(4);
    CHECK(find_sounds() == 4);
    check_notes(__LINE__, 4, 0);

    /* Silence at once, also of a note that sounds. */
    WAIT_SOON(find_sounds() == 5);
    type(" ");
    WAIT_SCREEN("[paused]");
    wait_ms(100);
    unsigned before = heard_now();
    wait_ms(300);
    CHECK(loudest(before, heard_now()) == 0);
    CHECK(sounds[4].to - sounds[4].from < 150);

    /* It goes on with the next note, and after a jump with the song's own instrument. */
    listen_again();
    type(" ");
    wait_sounds(2);
    check_notes(__LINE__, 2, 5);
    type(RIGHT);
    WAIT_SCREEN("\r0:08 /");
    wait_ms(50);
    listen_again();
    wait_sounds(4);
    unsigned first = 0;
    while (first < NOTES && pitch_of(&sounds[1]) > hz_of_note(first) * 1.02)
        first++;
    CHECK(first >= 16 && first <= 19); /* 1 is sure to be whole */
    for (unsigned i = 1; i < 4; i++)
        CHECK(near(pitch_of(&sounds[i]), hz_of_note(first + i - 1), 0.01));
    type(LEFT LEFT);
    WAIT_SCREEN("\r0:00 /");
    type("q");
    CHECK_END(&p, 0);
    remove_pty();
    wait_silence();
}

/* Paused by another program, it is late afterwards, and what it missed doesn't sound at once. */
static void test_late(void)
{
    char path[32];
    Play p;

    start(&p, "", "/dev/null", OUTPUT, ARGS(SONG));
    wait_sounds(2);
    snprintf(path, sizeof path, "/proc/%d", p.number);
    CHECK(update(path, (DbChange[]){ { .action = DB_SET, .key = "pause", .value.type = DB_OBJECT }, { 0 } }) == OK);
    wait_ms(2000);
    listen_again();
    CHECK(update(path, (DbChange[]){ { .action = DB_REMOVE, .key = "pause" }, { 0 } }) == OK);
    wait_sounds(4);
    CHECK(find_sounds() == 4);
    for (unsigned i = 1; i < 4; i++)
        CHECK(is_within(sounds[i].from - sounds[i - 1].from, NOTE_EVERY, 20));
    CHECK(process_tell(p.number, "stop") == OK);
    CHECK_END(&p, 0);
    CHECK_OUTPUT(SONG ": MIDI, 1 track, 0:12\n");
    wait_silence();
}

/* ---- How it ends ---- */

static void set_foreground(int number)
{
    Database *db = open_db(PTY "/settings", OPEN_WRITE);

    CHECK(db_set_empty(db, "foreground", DB_LIST) == OK);
    if (number)
        CHECK(db_set_int(db, "foreground/-", number) == OK);
    CHECK(db_close(db) == OK);
}

static void test_ends(void)
{
    enum { NEXT, NEXT_TWICE, Q, CTRL_C, CTRL_C_ALONE, STOP, ENDS };

    for (int way = 0; way < ENDS; way++) {
        bool before = way % 2 == 0; /* what the settings are at the start */
        Play p;

        create_pty();
        open_pty(PTY);
        set_settings(before, before);
        start_in_pty(&p, ARGS(STEPS, SONG, STEPS));
        WAIT_SCREEN("\r0:00 /");
        CHECK(settings_are(false, false));
        switch (way) {
        case NEXT_TWICE: /* the second one doesn't count for the next file */
            type("nn");
            WAIT_SCREEN(SONG);
            WAIT_SCREEN("\r0:01 / 0:12");
            type("n");
            WAIT_SCREEN(STEPS);
            type("q");
            break;
        case NEXT:
            type("n");
            WAIT_SCREEN(SONG);
            type("n");
            WAIT_SCREEN(STEPS);
            WAIT_SCREEN("\r0:01 /");
            type("n");
            break;
        case Q:
            type(RIGHT "q");
            break;
        case CTRL_C:
            set_foreground(p.number);
            type("\003");
            break;
        case CTRL_C_ALONE:
            type("\003");
            break;
        case STOP:
            CHECK(process_tell(p.number, "stop") == OK);
            break;
        }
        CHECK_END(&p, 0);
        CHECK(settings_are(before, before));
        CHECK_ERRORS("");
        if (way >= Q)
            CHECK(!strstr(look(), SONG));
        remove_pty();
    }
    wait_silence();
}

static void test_bad_files(void)
{
    Play p;

    put_tone("/tmp/a.wav", 500, 100);
    put_text("/tmp/b.txt", "just text");
    play_without_terminal(__LINE__, ARGS("/tmp/none.wav", "/tmp/b.txt", "/tmp", "/tmp/a.wav"), 1);
    CHECK_OUTPUT("/tmp/a.wav: 48000 Hz, 16-bit, mono, 0:00\n");
    CHECK_ERRORS("play: /tmp/none.wav: no such file or folder\n"
                 "play: /tmp/b.txt: this sound format isn't supported\n"
                 "play: /tmp: of another type\n");
    CHECK(find_sounds() == 1);

    /* The settings come back after a failure too. */
    create_pty();
    open_pty(PTY);
    start_in_pty(&p, ARGS("/tmp/a.wav", "/tmp/b.txt"));
    CHECK_END(&p, 1);
    CHECK(settings_are(true, true));
    remove_pty();
    wait_silence();

    play_without_terminal(__LINE__, ARGS("-q"), 2);
    CHECK_ERRORS("usage: play [-q] FILE...\n");
    play_without_terminal(__LINE__, ARGS("-x", "/tmp/a.wav"), 2);
    CHECK_ERRORS("usage: play [-q] FILE...\n");
    play_without_terminal(__LINE__, ARGS("-q", "-q", "/tmp/a.wav"), 2);
    play_without_terminal(__LINE__, (const char *[]){ NULL }, 2);
    CHECK_OUTPUT("");
}

/* As large as most songs are, and more than midifile takes. */
static void test_large_file(void)
{
    const uint32_t frames = 3 << 20;

    begin_wav(RATE, frames);
    memset(file + file_size, 0, frames * 2);
    put("/tmp/large.wav", file, file_size + frames * 2);

    Play p;

    start(&p, "", "/dev/null", OUTPUT, ARGS("/tmp/large.wav"));
    WAIT_SOON(strcmp(text_of(OUTPUT), "/tmp/large.wav: 48000 Hz, 16-bit, mono, 1:05\n") == 0);
    CHECK_OUTPUT("/tmp/large.wav: 48000 Hz, 16-bit, mono, 1:05\n");
    CHECK(process_tell(p.number, "stop") == OK);
    CHECK_END(&p, 0);
    CHECK(update("/tmp", (DbChange[]){ { .action = DB_REMOVE, .key = "large.wav" }, { 0 } }) == OK);
    wait_silence();
}

static void test_no_stream(void)
{
    Stream *taken[AUDIO_SAMPLE_STREAMS];

    put_tone("/tmp/a.wav", 500, 100);
    for (int midi = 0; midi < 2; midi++) {
        for (int i = 0; i < AUDIO_SAMPLE_STREAMS; i++) {
            Error e = ERROR_TOO_MANY_OPEN;

            WAIT_SOON((e = stream_open(midi ? "/dev/audio/midi" : "/dev/audio/data", OPEN_WRITE, &taken[i], 0)) !=
                      ERROR_TOO_MANY_OPEN);
            CHECK(e == OK);
        }
        play_without_terminal(__LINE__, midi ? ARGS(SONG, "/tmp/a.wav") : ARGS("/tmp/a.wav", SONG), 1);
        CHECK_OUTPUT("");
        CHECK_ERRORS("play: too many sounds are playing\n");
        for (int i = 0; i < AUDIO_SAMPLE_STREAMS; i++)
            CHECK(stream_close(taken[i]) == OK);
    }
}

/* ---- Half a terminal ---- */

static void test_half_terminal(void)
{
    Play p;

    put_tone("/tmp/a.wav", 500, 1300);

    /* Only the output: no keys, no time, and the settings stay. */
    create_pty();
    open_pty(PTY);
    start(&p, PTY, "/dev/null", PTY "/output", ARGS("/tmp/a.wav"));
    WAIT_SCREEN("0:01\r\n");
    CHECK(settings_are(true, true));
    CHECK_END(&p, 0);
    CHECK(!strstr(look(), " / "));

    /* Only the input: keys, but no time. */
    start(&p, PTY, PTY "/input", OUTPUT, ARGS("/tmp/a.wav", STEPS));
    WAIT_SOON(strstr(text_of(OUTPUT), STEPS));
    CHECK(settings_are(false, false));
    type("q");
    CHECK_END(&p, 0);
    CHECK_OUTPUT("/tmp/a.wav: 48000 Hz, 16-bit, mono, 0:01\n" STEPS ": 16000 Hz, 16-bit, mono, 0:20\n");

    /* -q: keys, and nothing is written. */
    seen_size = 0;
    start_in_pty(&p, ARGS("-q", STEPS));
    WAIT_SOON(settings_are(false, false));
    wait_ms(100);
    type("q");
    CHECK_END(&p, 0);
    look();
    CHECK(seen_size == 0);

    /* No terminal, though there is a TERMINAL. */
    start(&p, "/shared/none", PTY "/input", OUTPUT, ARGS("/tmp/a.wav"));
    CHECK_END(&p, 0);
    CHECK(settings_are(true, true));
    CHECK_OUTPUT("/tmp/a.wav: 48000 Hz, 16-bit, mono, 0:01\n");
    remove_pty();
    wait_silence();
}

/* It plays to the end. */
static void test_terminal_goes_away(void)
{
    const char *own_name = program_name;
    void *own_program = program;
    size_t own_size = program_size;
    char folder[40], input[60], output[60];
    Started owner;
    Play p;

    put_tone("/tmp/a.wav", 500, 1500);
    program_name = "use-pty";
    program = program_file("use-pty", &program_size);
    start_waiting(&owner, "o", "", "");
    mem_free(program);
    program_name = own_name;
    program = own_program;
    program_size = own_size;

    snprintf(folder, sizeof folder, "/proc/%d/shared/pty1", owner.number);
    snprintf(input, sizeof input, "%s/input", folder);
    snprintf(output, sizeof output, "%s/output", folder);
    open_pty(folder);
    start(&p, folder, input, output, ARGS("/tmp/a.wav"));
    WAIT_SCREEN("\r0:00 /");
    CHECK(process_end(owner.number) == OK);
    wait_end(&owner);
    CHECK_END(&p, 0);
    wait_silence();
    CHECK(find_sounds() == 1 && is_within(sounds[0].to - sounds[0].from, 1500, 25));
    close_pty();
}

/* ---- */

static void run(void (*test)(void), const char *name)
{
    size_t before = settled_memory();
    uint64_t start_us = time_now_us();

    int failures = atomic_load(&test_failures);

    test();
    if (atomic_load(&test_failures) != failures)
        log_sounds();
    /* What the test left in /tmp is overwritten, not added. */
    put(OUTPUT, "", 0);
    put(ERRORS, "", 0);
    put("/tmp/a.wav", "", 0);
    put("/tmp/b.wav", "", 0);
    put("/tmp/c.wav", "", 0);
    put("/tmp/b.txt", "", 0);
    log_info("test", "%s: %u ms", name, (unsigned)((time_now_us() - start_us) / 1000));
    check_memory(before);
}

#define RUN(test) run(test, #test)

void kernel_main(void)
{
    make_speaker();
    program_tests_init("library-in-terminal");
    process_folder_init();
    processes_start_thread();
    drivers_start(speaker_drivers);
    file = mem_alloc((6 << 20) + 100);
    CHECK(file);
    if (!file)
        test_end();
    CHECK(thread_create("speaker", play_pieces, NULL, 16 * KB, PRIORITY_NORMAL));
    put_steps();
    put_song();
    put_tone("/tmp/a.wav", 500, 100);
    for (const char **path = ARGS(OUTPUT, ERRORS, "/tmp/b.wav", "/tmp/c.wav", "/tmp/b.txt"); *path; path++)
        put(*path, "", 0);
    /* What audio takes only once. */
    Stream *notes;
    play_without_terminal(__LINE__, ARGS("/tmp/a.wav"), 0);
    CHECK(stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) == OK && stream_close(notes) == OK);

    RUN(test_tone);
    RUN(test_in_order);
    RUN(test_pause);
    RUN(test_jumps);
    RUN(test_notes);
    RUN(test_late);
    RUN(test_ends);
    RUN(test_bad_files);
    RUN(test_large_file);
    RUN(test_no_stream);
    RUN(test_half_terminal);
    RUN(test_terminal_goes_away);
    test_end();
}
