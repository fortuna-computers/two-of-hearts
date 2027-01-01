/* init: the first program. Opens the terminal with the shell, or what its setting says, and again each time that it
 * ends. Full description: doc/internals/init.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../shell/shell.h" /* line_read */
#include "base2h/base2h.h"
#include "message.h"
#include "res2h/res2h.h"

#define PATH "/rom/bin:/sd/bin"
#define HOME "/home"          /* the kernel's link to HOME_ON_CARD */
#define HOME_ON_CARD "/sd/home" /* created by this path: nothing is created through a link whose target is missing */
#define DEFAULT_PROGRAM "/rom/bin/terminal /rom/bin/shell"
#define SETTING "the program in /settings/init"
#define SETTING_SIZE 2048
#define TEXT_SIZE (PATH_SIZE + 128)

#define SECOND_US 1000000
#define FALL_US (5 * SECOND_US)   /* an end sooner than this after the opening is a fall */
#define FALLS_MOST 3              /* in a row */
#define REASON_US (2 * SECOND_US) /* for reading why it ended, before the next one empties the screen */
#define STOP_US (3 * SECOND_US)   /* after "stop", before it is ended by force. The terminal gives its program 2 s */
#define FORCED_US SECOND_US
#define KEYBOARD_US SECOND_US     /* between two tries of opening it */
#define NEVER INT64_MAX

static Handle *signals;
static bool stop_asked;
static int child; /* the number of the program that is open; 0: none */
static B2hEnd child_end;

/* ---- Waiting ---- */

static int64_t now_us(void)
{
    int64_t us = 0;

    b2h_clock_uptime(&us);
    return us;
}

static void log_error_of(const char *what, Error e)
{
    char line[TEXT_SIZE];

    snprintf(line, sizeof line, "%s: %s", what, res2h_error_text(e));
    b2h_log(line);
}

static void take_signals(void)
{
    B2hSignal signal;

    while (b2h_signal_read(&signal, 0) == OK) {
        if (signal.type == B2H_SIGNAL_STOP) {
            stop_asked = true;
        } else if (signal.type == B2H_SIGNAL_CHILD_ENDED && signal.child.number == child) {
            child_end = signal.child;
            child = 0;
        }
    }
}

/* Until a signal came, `other` is ready, if it isn't NULL, or the time came: then it returns false. */
static bool wait_until(int64_t time, Handle *other)
{
    Wait waits[] = { { .handle = signals, .wanted = WAIT_READ }, { .handle = other, .wanted = WAIT_READ } };
    uint32_t limit = FOREVER;

    if (time != NEVER) {
        int64_t left = time - now_us();

        if (left <= 0)
            return false;
        limit = (uint32_t)((left + 999) / 1000);
    }

    Error e = res2h_wait(waits, other ? 2 : 1, limit);

    if (e != OK && e != ERROR_TIME_LIMIT) { /* without it nothing works. The kernel opens kshell */
        log_error_of("waiting", e);
        exit((int)e);
    }
    take_signals();
    return true;
}

static void pause_for(int64_t us)
{
    int64_t end = now_us() + us;

    while (!stop_asked && wait_until(end, NULL))
        ;
}

static void wait_end_until(int64_t time)
{
    while (child && wait_until(time, NULL))
        ;
}

/* Of the child. Once "stop" comes, it has to end too. */
static void wait_end(void)
{
    while (child && !stop_asked)
        wait_until(NEVER, NULL);
    if (!child)
        return;
    b2h_process_stop(child);
    wait_end_until(now_us() + STOP_US);
    if (!child)
        return;
    b2h_log("its program didn't answer \"stop\", and is ended by force");
    b2h_process_end(child);
    wait_end_until(now_us() + FORCED_US);
}

/* False: it can't be read now. */
static bool take_press(B2hKeyboard *keyboard, bool *pressed)
{
    B2hKeyEvent event;
    Error e;

    while ((e = b2h_keyboard_read(keyboard, &event, 0)) == OK || e == ERROR_STREAM_LOST)
        if (e == OK && event.action == B2H_PRESSED)
            *pressed = true;
    return e == ERROR_TIME_LIMIT;
}

/* The keyboard is open only meanwhile: what is opened next needs it. */
static void wait_key(void)
{
    B2hKeyboard *keyboard;
    Error e, logged = OK;
    bool pressed = false;

    while (!stop_asked && !pressed) {
        if ((e = b2h_keyboard_open(&keyboard)) != OK) {
            if (e != logged) /* once, and not each second */
                log_error_of("the keyboard", e);
            logged = e;
            pause_for(KEYBOARD_US);
            continue;
        }

        bool works = true;

        while (works && !stop_asked && !pressed) {
            wait_until(NEVER, b2h_keyboard_handle(keyboard));
            works = take_press(keyboard, &pressed);
        }
        b2h_keyboard_close(keyboard);
        if (!works)
            pause_for(KEYBOARD_US);
    }
}

/* ---- The home folder ---- */

/* Init's current folder, which what it opens inherits: the home, which is created if the card has none. It is done
 * before each opening, since the card may have been put in, taken out or changed. Why the home isn't it goes to the
 * log, once until that changes. */
static void go_home(void)
{
    static char logged[TEXT_SIZE];
    char wrong[TEXT_SIZE] = "";
    B2hFileInfo info;
    bool has_card = b2h_file_info("/sd", &info) == OK;

    if (has_card) {
        Error e = b2h_folder_create(HOME_ON_CARD);

        if (e == OK)
            b2h_log("created " HOME_ON_CARD);
        else if (e != ERROR_FILE_EXISTS && b2h_file_info(HOME_ON_CARD, &info) != OK) /* read-only: also if there */
            snprintf(wrong, sizeof wrong, "%s: %s", HOME_ON_CARD, res2h_error_text(e));
    }

    Error e = b2h_program_set_folder(HOME);

    if (e != OK) {
        if (has_card && !wrong[0])
            snprintf(wrong, sizeof wrong, "%s: %s", HOME, res2h_error_text(e));
        if (b2h_program_set_folder("/sd") != OK && (e = b2h_program_set_folder("/")) != OK)
            log_error_of("/", e);
    }
    if (wrong[0] && strcmp(wrong, logged) != 0)
        b2h_log(wrong);
    strcpy(logged, wrong);
}

/* ---- Opening a program ---- */

/* How one opening went. */
typedef struct {
    bool went_well; /* it ended by itself, with the result 0 */
    bool is_fall;
    bool is_missing;  /* there is no such program */
    bool said_reason; /* init wrote it */
    char name[NAME_SIZE]; /* of the program, cut if it is too long */
} Life;

static const char *name_of(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

static Error start(const Command *command)
{
    const char **args = malloc(((size_t)command->count + 1) * sizeof *args);

    if (!args)
        return ERROR_NO_MEMORY;
    for (int i = 0; i < command->count; i++)
        args[i] = command->words[i].text;
    args[command->count] = NULL;

    Error e = args[0][0] == '/' ? b2h_process_start(args[0], args, NULL, NULL, NULL, &child) : ERROR_FILE_BAD_NAME;

    free(args);
    if (e != OK)
        child = 0;
    return e;
}

static Life fail_to_open(const char *what, const char *why, bool is_missing)
{
    char text[TEXT_SIZE];

    snprintf(text, sizeof text, "%s: %s", what, why);
    message_write(text);
    return (Life){ .is_fall = true, .is_missing = is_missing, .said_reason = true };
}

/* The program of a line that could be read, until its end. */
static Life live(const Command *command)
{
    const char *path = command->words[0].text, *name = name_of(path);
    char text[TEXT_SIZE];
    int64_t opened = now_us();
    Error e = start(command);

    if (e != OK)
        return fail_to_open(path, res2h_error_text(e),
                            e == ERROR_FILE_NOT_FOUND || e == ERROR_FILE_NOT_FOLDER || e == ERROR_FILE_BAD_NAME);
    wait_end();
    if (stop_asked)
        return (Life){ 0 };

    Life life = { .is_fall = now_us() - opened < FALL_US };

    snprintf(life.name, sizeof life.name, "%s", name);
    if (child_end.how == B2H_FINISHED) { /* of an error the program has told by itself */
        life.went_well = child_end.result == 0;
        snprintf(text, sizeof text, "%s ended with result %d", name, child_end.result);
        b2h_log(text);
    } else {
        life.said_reason = true;
        snprintf(text, sizeof text, "%s %s", name,
                 child_end.how == B2H_CRASHED ? "crashed, the log says why" : "was stopped");
        message_write(text);
    }
    return life;
}

/* `program` has a path and its arguments, written as in the shell. */
static Life open_program(const char *program)
{
    Line line;
    const char *wrong = line_read(program, &line);

    if (wrong)
        return fail_to_open(SETTING, wrong, true);

    const Command *command = &line.commands[0];
    Life life;

    if (line.count == 0)
        life = fail_to_open(SETTING, "it is empty", true);
    else if (line.count > 1 || line.background || command->input.text || command->output.text || command->error.text)
        life = fail_to_open(SETTING, "only one program and its arguments can be there", true);
    else
        life = live(command);
    line_free(&line);
    return life;
}

/* ---- Again and again ---- */

/* When nothing else on the screen says why init gives up. */
static void tell_falls(const char *name)
{
    char text[TEXT_SIZE], result[32] = "";

    if (child_end.result != 0)
        snprintf(result, sizeof result, ", with result %d", child_end.result);
    snprintf(text, sizeof text, "%s ended %d times in a row, right after it opened%s", name, FALLS_MOST, result);
    message_write(text);
}

/* One opening, and what comes before the next one. */
static void open_once(void)
{
    static bool only_default; /* the setting's program fell too often */
    static int falls;
    static char program[SETTING_SIZE];

    if (only_default)
        strcpy(program, DEFAULT_PROGRAM);
    else
        b2h_settings_get_text("init", "program", DEFAULT_PROGRAM, program, sizeof program);

    bool is_default = strcmp(program, DEFAULT_PROGRAM) == 0;

    go_home();

    Life life = open_program(program);

    if (stop_asked)
        return;
    falls = life.is_fall ? falls + 1 : 0;
    if (falls < FALLS_MOST && !(life.is_missing && !is_default)) {
        if (!life.went_well)
            pause_for(REASON_US);
        return;
    }

    falls = 0;
    if (!life.said_reason)
        tell_falls(life.name);
    if (is_default) {
        message_write("Press a key to try again");
        wait_key();
    } else {
        pause_for(REASON_US);
    }
    only_default = !is_default;
}

int main(void)
{
    Error e = b2h_signal_handle(&signals);

    if (e != OK) {
        log_error_of("signals", e);
        return (int)e;
    }
    take_signals();
    if ((e = b2h_program_set_env("PATH", PATH)) != OK)
        log_error_of("PATH", e);
    if ((e = b2h_program_set_env("HOME", HOME)) != OK)
        log_error_of("HOME", e);
    while (!stop_asked)
        open_once();
    message_hide();
    return 0;
}
