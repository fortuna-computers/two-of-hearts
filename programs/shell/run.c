/* Running a line: finding its programs, opening its files, starting and waiting. See shell.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

/* A command of a line, ready to start. */
typedef struct {
    const OwnCommand *own; /* NULL: a program */
    char path[PATH_SIZE];  /* of the program */
    TextList args;
    Stream *input, *output, *error; /* NULL: those of the shell */
} Ready;

/* The programs of a line that was started. */
typedef struct Job {
    struct Job *next;
    int running[COMMANDS_MOST]; /* their numbers */
    int count;
    int last;       /* the number of the line's last one */
    B2hEnd end;     /* of the last one, once it ended */
    bool is_silent; /* it didn't start whole, and nobody asks how it ended */
} Job;

static Job *jobs; /* in the order in which they started */

/* ---- Errors ---- */

static bool fail(const char *what, const char *why)
{
    fprintf(stderr, "%s: %s\n", what, why);
    return false;
}

static bool fail_with(const char *what, Error e)
{
    return fail(what, res2h_error_text(e));
}

/* ---- The children ---- */

static _Noreturn void stop_all(void)
{
    for (const Job *job = jobs; job; job = job->next)
        for (int i = 0; i < job->count; i++)
            b2h_process_stop(job->running[i]);
    exit(0);
}

static void child_ended(const B2hEnd *end)
{
    b2h_process_wait(end->number, NULL, 0); /* or the library would keep it */
    for (Job *job = jobs; job; job = job->next)
        for (int i = 0; i < job->count; i++)
            if (job->running[i] == end->number) {
                job->running[i] = job->running[--job->count];
                if (end->number == job->last)
                    job->end = *end;
                return;
            }
}

static Error take_signal(uint32_t limit_ms)
{
    B2hSignal signal;
    Error e = b2h_signal_read(&signal, limit_ms);

    if (e != OK)
        return e;
    if (signal.type == B2H_SIGNAL_STOP)
        stop_all();
    if (signal.type == B2H_SIGNAL_CHILD_ENDED)
        child_ended(&signal.child);
    return OK;
}

static void take_signals(void)
{
    while (take_signal(0) == OK)
        ;
}

static void forget(Job *job)
{
    for (Job **at = &jobs; *at; at = &(*at)->next)
        if (*at == job) {
            *at = job->next;
            break;
        }
    free(job);
}

static Job *new_job(void)
{
    Job *job = calloc(1, sizeof *job), **at = &jobs;

    while (*at)
        at = &(*at)->next;
    *at = job;
    return job;
}

static int result_of(const B2hEnd *end)
{
    return end->how == B2H_FINISHED ? end->result : RESULT_FAILED;
}

/* `start` begins each line that this writes. Writes nothing for the result 0. */
static void tell_end(const char *start, const B2hEnd *end)
{
    if (end->how == B2H_CRASHED)
        fprintf(stderr, "%scrashed, the log says why\n", start);
    else if (end->how == B2H_STOPPED)
        fprintf(stderr, "%sstopped\n", start);
    else if (end->result != 0)
        fprintf(stderr, "%sresult %d\n", start, end->result);
}

void run_tell_ended(void)
{
    take_signals();
    for (Job *job = jobs, *next; job; job = next) {
        char start[24];

        next = job->next;
        if (job->count > 0)
            continue;
        snprintf(start, sizeof start, "[%d] ", job->last);
        if (!job->is_silent) {
            if (job->end.how == B2H_FINISHED && job->end.result == 0)
                fprintf(stderr, "%sended\n", start);
            else
                tell_end(start, &job->end);
        }
        forget(job);
    }
}

/* ---- Getting a line ready ---- */

bool run_next_folder(const char **at, char folder[PATH_SIZE])
{
    if (!*at) {
        *at = b2h_program_env("PATH");
        if (!*at)
            *at = "/rom/bin:/sd/bin";
    }
    while (**at) {
        size_t size = strcspn(*at, ":");
        bool fits = size > 0 && size < PATH_SIZE;

        if (fits) {
            memcpy(folder, *at, size);
            folder[size] = '\0';
        }
        *at += size + ((*at)[size] == ':');
        if (fits && b2h_program_full_path(folder, folder, PATH_SIZE) == OK)
            return true;
    }
    return false;
}

/* Where the program is that a name without "/" means. */
static bool find_in_path(const char *name, char path[PATH_SIZE])
{
    char folder[PATH_SIZE];

    for (const char *at = NULL; run_next_folder(&at, folder);) {
        Res2hInfo info = { 0 };

        if (snprintf(path, PATH_SIZE, "%s/%s", folder, name) < PATH_SIZE && res2h_info_at(path, &info) == OK &&
            info.type == RES2H_BLOCK)
            return true;
    }
    return false;
}

static bool find_program(const char *name, Ready *ready)
{
    if (strchr(name, '/')) {
        Error e = b2h_program_full_path(name, ready->path, PATH_SIZE);

        return e == OK || fail_with(name, e);
    }
    ready->own = command_find(name);
    return ready->own || (*name && find_in_path(name, ready->path)) || fail(*name ? name : "\"\"", "no such command");
}

static bool expand(const Word *word, TextList *list)
{
    Error e = word_expand(word, list);

    return e == OK || fail(word->text, e == ERROR_NOT_FOUND ? "nothing fits" : res2h_error_text(e));
}

static bool open_file(const Word *word, unsigned how, Stream **stream)
{
    TextList names = { 0 };
    char path[PATH_SIZE];
    bool ok = true;

    if (!word->text)
        return true;
    if (!expand(word, &names)) {
        ok = false;
    } else if (names.count > 1) {
        ok = fail(word->text, "more than one file fits");
    } else {
        Error e = b2h_program_full_path(names.items[0], path, sizeof path);

        if (e == OK)
            e = res2h_stream_open(path, how, stream, FOREVER);
        if (e != OK)
            ok = fail_with(names.items[0], e);
    }
    list_free(&names);
    return ok;
}

static bool open_files(const Command *command, Ready *ready)
{
    const unsigned write = OPEN_WRITE | OPEN_CREATE;

    return open_file(&command->input, OPEN_READ, &ready->input) &&
           open_file(&command->output, write | (command->output_at_end ? OPEN_END : OPEN_EMPTY), &ready->output) &&
           open_file(&command->error, write | OPEN_EMPTY, &ready->error);
}

static bool get_command_ready(const Command *command, Ready *ready)
{
    const Word name = { .text = command->words[0].text }; /* its wildcards are ordinary characters */

    if (!find_program(name.text, ready) || !expand(&name, &ready->args))
        return false;
    for (int i = 1; i < command->count; i++)
        if (!expand(&command->words[i], &ready->args))
            return false;
    return true;
}

/* The files are opened last, since that may create or empty them. */
static bool get_ready(const Line *line, Ready *ready)
{
    for (int i = 0; i < line->count; i++)
        if (!get_command_ready(&line->commands[i], &ready[i]))
            return false;
    for (int i = 0; i < line->count; i++)
        if (!open_files(&line->commands[i], &ready[i]))
            return false;
    return true;
}

static void close_stream(Stream **stream)
{
    if (*stream)
        res2h_stream_close(*stream);
    *stream = NULL;
}

static void close_files(Ready *ready)
{
    close_stream(&ready->input);
    close_stream(&ready->output);
    close_stream(&ready->error);
}

/* ---- Starting ---- */

/* The path of the shell itself. */
static Error own_path(char path[PATH_SIZE])
{
    char info_path[PATH_SIZE];
    Database *info;
    const char *shared = b2h_process_shared(); /* /proc/12/shared */

    snprintf(info_path, sizeof info_path, "%.*s/info", (int)(strrchr(shared, '/') - shared), shared);

    Error e = res2h_db_open(info_path, OPEN_READ, &info, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_get_text(info, "path", path, PATH_SIZE, NULL);
    res2h_db_close(info);
    return e;
}

/* One of the shell's own commands, in a second copy of the shell: Ctrl-C, pipes and files then work as for any
 * program. */
static Error start_own(const Ready *ready, bool in_front, int *number)
{
    char path[PATH_SIZE];
    const char **args = malloc(((size_t)ready->args.count + 3) * sizeof *args);
    Error e = args ? own_path(path) : ERROR_NO_MEMORY;

    if (e == OK) {
        args[0] = "shell";
        args[1] = in_front && terminal_is_there() ? COMMAND_IN_FRONT : COMMAND;
        memcpy(args + 2, ready->args.items, ((size_t)ready->args.count + 1) * sizeof *args); /* with the NULL */
        e = b2h_process_start(path, args, ready->input, ready->output, ready->error, number);
    }
    free(args);
    return e;
}

static Error start_command(Ready *ready, bool in_front, Job *job)
{
    Error e = ready->own ? start_own(ready, in_front, &job->last) :
              b2h_process_start(ready->path, (const char **)ready->args.items, ready->input, ready->output, ready->error,
                                &job->last);

    if (e == OK)
        job->running[job->count++] = job->last;
    close_files(ready); /* or who reads from a pipe would never see its end */
    return e;
}

/* What a program in the background reads: nothing. */
static Error give_empty_input(Ready *ready)
{
    Stream *writer;
    Error e = b2h_pipe_create(&ready->input, &writer);

    if (e == OK)
        res2h_stream_close(writer);
    return e;
}

static bool start_all(const Line *line, Ready *ready, Job *job)
{
    Error e = line->background && !ready[0].input ? give_empty_input(&ready[0]) : OK;

    for (int i = 0; i < line->count; i++) {
        if (e == OK && i < line->count - 1)
            e = b2h_pipe_create(&ready[i + 1].input, &ready[i].output);
        if (e == OK)
            e = start_command(&ready[i], !line->background, job);
        if (e != OK)
            return fail_with(ready[i].args.items[0], e);
    }
    return true;
}

/* ---- Running ---- */

/* Until all of them ended. Returns the result of the last one. */
static int wait_for_front(Job *job)
{
    Error e = OK;

    while (job->count > 0 && e == OK)
        e = take_signal(FOREVER);
    if (e != OK) {
        fail_with("waiting", e);
        return RESULT_FAILED; /* what goes on is told of later, as in the background */
    }

    int result = result_of(&job->end);

    if (terminal_is_there()) {
        terminal_take_back();
        /* After Ctrl-C the terminal has written ^C, and that is enough. */
        if (job->end.how != B2H_STOPPED)
            tell_end("", &job->end);
    } else {
        tell_end("", &job->end);
    }
    forget(job);
    return result;
}

static int start_line(const Line *line, Ready *ready)
{
    Job *job = new_job();

    if (!job) {
        fail_with(ready[0].args.items[0], ERROR_NO_MEMORY);
        return RESULT_FAILED;
    }

    bool in_front = !line->background;

    if (in_front && terminal_is_there())
        terminal_give();
    if (!start_all(line, ready, job)) {
        job->is_silent = true;
        for (int i = 0; i < job->count; i++)
            b2h_process_stop(job->running[i]);
        return RESULT_FAILED;
    }
    if (!in_front) {
        fprintf(stderr, "[%d]\n", job->last);
        return 0;
    }
    if (terminal_is_there())
        terminal_set_front(job->running, job->count);
    return wait_for_front(job);
}

static bool runs_inside(const Line *line, const Ready *ready)
{
    const Command *command = &line->commands[0];

    return line->count == 1 && !line->background && ready[0].own && ready[0].own->inside && !command->input.text &&
           !command->output.text && !command->error.text;
}

static int run_inside(const Ready *ready)
{
    int result = command_run(ready->own, ready->args.count, ready->args.items);

    if (!must_exit)
        tell_end("", &(B2hEnd){ .how = B2H_FINISHED, .result = result });
    return result;
}

int run_line(const char *text)
{
    Line line;
    const char *wrong = line_read(text, &line);

    if (wrong) {
        fprintf(stderr, "%s\n", wrong);
        return RESULT_FAILED;
    }
    if (line.count == 0)
        return 0;

    Ready *ready = calloc((size_t)line.count, sizeof *ready);
    int result = RESULT_FAILED;

    if (!ready)
        fail_with(line.commands[0].words[0].text, ERROR_NO_MEMORY);
    else if (get_ready(&line, ready))
        result = runs_inside(&line, ready) ? run_inside(ready) : start_line(&line, ready);
    for (int i = 0; ready && i < line.count; i++) {
        close_files(&ready[i]);
        list_free(&ready[i].args);
    }
    free(ready);
    line_free(&line);
    return result;
}

/* ---- The input, and the beginning ---- */

static Handle *signals;

Error run_begin(void)
{
    Error e = terminal_begin();

    return e == OK ? b2h_signal_handle(&signals) : e;
}

Error run_wait_input(Stream *other, uint32_t limit_ms)
{
    Wait waits[] = {
        { .handle = signals, .wanted = WAIT_READ },
        { .handle = HANDLE(b2h_program_input()), .wanted = WAIT_READ },
        { .handle = HANDLE(other), .wanted = WAIT_READ },
    };

    take_signals();
    return res2h_wait(waits, other ? 3 : 2, limit_ms);
}
