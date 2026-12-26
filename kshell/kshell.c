/* The thread: opening, reading a line, running it, closing. */
#include "kshell.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>

#include "internal.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "program.h"
#include "version.h" /* the Makefile writes it */

#define STACK (16 * 1024)
#define PROMPT "kshell> "

static _Atomic(Thread *) kshell_thread;
static Thread *work_thread;
static atomic_bool asked;
static bool closing; /* changed by a command, while the other thread waits for it */

static KshellHistory history;
static KshellLine line;
static Less less;

void kshell_ask(void)
{
    atomic_store(&asked, true); /* first: the thread may be about to look */
    Thread *t = atomic_load(&kshell_thread);
    if (t)
        thread_wake(t);
}

void kshell_close(void)
{
    closing = true;
}

/* ---- Running a command, in a thread of its own: one that gets stuck doesn't stop kshell ---- */

static const char *command; /* what to run; the other thread waits meanwhile */
static atomic_bool working;

static void run_work(void *arg)
{
    (void)arg;
    for (;;) {
        while (!atomic_load(&working))
            thread_sleep(FOREVER);
        command_run(kshell_commands, command);
        atomic_store(&working, false);
        thread_wake(atomic_load(&kshell_thread));
    }
}

/* ---- Showing ---- */

static void show_in_less(const OutputText *output)
{
    unsigned rows = view_rows();
    KshellKey key;

    less_open(&less, output->text, output->size, view_columns(), rows, output->show_end);
    for (unsigned i = 1; i < rows; i++) /* what is on the screen goes up, instead of being lost */
        view_print(COLOR_NORMAL, "\n");
    do {
        less_show(&less);
        key = view_wait_key();
        if (key == KEY_NEW_SCREEN) {
            rows = view_rows();
            less_resize(&less, view_columns(), rows);
        }
    } while (less_key(&less, key));
    view_move(0, rows - 1); /* the page stays, and the prompt comes below it */
    view_restart_line();
}

static void show_output(void)
{
    output_finish();
    OutputText output = output_text();
    if (text_count_rows(output.text, output.size, view_columns()) > view_rows() - 1)
        show_in_less(&output);
    else
        text_show(output.text, 0, output.size);
}

/* From an empty output to its text on the screen. */
static void run_command(const char *text)
{
    output_clear();
    command = text;
    atomic_store(&working, true);
    thread_wake(work_thread);
    while (atomic_load(&working))
        thread_sleep(FOREVER);
    show_output();
}

static void show_title(void)
{
    uint64_t seconds = time_now_us() / 1000000;
    char text[128];

    snprintf(text, sizeof text, "\nTwo of Hearts %s, %" PRIu64 ":%02u:%02u since the start\n",
             VERSION, seconds / 3600, (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
    view_print(COLOR_TITLE, text);
    view_print(COLOR_DIM, "The programs are paused until exit. help lists the commands.\n");
}

/* All that a new screen lost, but the older commands. Below it comes the line being typed. */
static void show_again(void)
{
    OutputText output = output_text();

    show_title();
    text_show_end(output.text, output.size, view_columns(), view_rows() - 1);
}

/* ---- Typing ---- */

/* A second Tab, when the first could add nothing, shows what the word may be. */
static void press_tab(bool again)
{
    size_t size = line.size;
    bool several = command_complete(kshell_commands, &line);

    if (line.size != size)
        history_changed(&history);
    if (!several || !again)
        return;
    output_clear();
    command_list(kshell_commands, &line);
    view_print(COLOR_NORMAL, "\n");
    show_output();
}

/* False: Ctrl-D in an empty line. */
static bool read_line(void)
{
    KshellKey key = 0, before;

    line_set(&line, "");
    for (;;) {
        line_show(&line, COLOR_TITLE, PROMPT);
        before = key;
        key = view_wait_key();
        if (key == KEY_ENTER)
            break;
        if (key == KEY_CTRL('D') && line.size == 0)
            break;
        if (key == KEY_UP)
            history_up(&history, &line);
        else if (key == KEY_DOWN)
            history_down(&history, &line);
        else if (key == KEY_NEW_SCREEN)
            show_again();
        else if (key == KEY_TAB)
            press_tab(before == KEY_TAB);
        else if (line_key(&line, key))
            history_changed(&history);
    }
    view_print(COLOR_NORMAL, "\n");
    history_add(&history, line.text);
    return key == KEY_ENTER;
}

/* ---- */

static void run_session(void)
{
    programs_pause();
    log_set_console(false);
    view_open();
    show_title();
    run_command("check");

    closing = false;
    while (!closing && read_line())
        run_command(line.text);

    view_close();
    atomic_store(&asked, false); /* what was asked while it was open; from here on it counts */
    log_set_console(true);
    programs_resume();
}

static void run_kshell(void *arg)
{
    (void)arg;
    atomic_store(&kshell_thread, thread_self()); /* kshell_init may not have done it yet */
    for (;;) {
        while (!atomic_load(&asked))
            thread_sleep(FOREVER);
        run_session();
    }
}

void kshell_init(void)
{
    view_init();
    work_thread = thread_create("kshell-work", run_work, NULL, STACK, PRIORITY_HIGH);
    if (!work_thread || !thread_create("kshell", run_kshell, NULL, STACK, PRIORITY_HIGH))
        kernel_crash("cannot create kshell's threads");
}
