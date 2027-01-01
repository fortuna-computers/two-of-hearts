/* The thread: opening, reading a line, running it, closing. */
#include "kshell.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "pc-link/pc-link.h"
#include "platform.h"
#include "platform_limits.h"
#include "process.h"
#include "version.h" /* the Makefile writes it */

static _Atomic(Thread *) kshell_thread;
static Thread *work_thread;
static atomic_bool asked;
static Lock reason_lock;    /* covers the next one, together with `asked` */
static char reason[128];    /* why the kernel opened kshell, or "" */
static bool closing; /* changed by a command, while the other thread waits for it */

static KshellHistory history;
static KshellLine line;
static KshellLine script_line; /* apart, so that what a person is typing stays */
static Less less;

void kshell_ask(void)
{
    atomic_store(&asked, true); /* first: the thread may be about to look */
    Thread *t = atomic_load(&kshell_thread);
    if (t)
        thread_wake(t);
}

void kshell_ask_because(const char *text)
{
    lock(&reason_lock); /* or a kshell that is closing could forget only one of the two */
    snprintf(reason, sizeof reason, "%s", text);
    kshell_ask();
    unlock(&reason_lock);
}

void kshell_close(void)
{
    closing = true;
}

void kshell_wait(uint32_t ms)
{
    if (!part_after_crash()) {
        thread_sleep(ms);
        return;
    }
    uint64_t start = time_now_us();
    while (time_now_us() - start < ms * 1000ull)
        ;
}

/* ---- The other thread: what gets stuck in it doesn't stop kshell ---- */

static void (*work)(void); /* what to run; the first thread waits meanwhile */
static atomic_bool working;

static void run_work(void *arg)
{
    (void)arg;
    for (;;) {
        while (!atomic_load(&working))
            thread_sleep(FOREVER);
        work();
        atomic_store(&working, false);
        thread_wake(atomic_load(&kshell_thread));
    }
}

#define STUCK_US 5000000
#define PROGRESS_US 200000 /* between two looks at it */

/* Where to ask about something stuck: the screen itself may be what is stuck. */
typedef enum { ASK_ON_BOTH, ASK_ON_CABLE } AskWhere;

static bool from_script; /* the present command */

static bool read_script_line(KshellLine *to);

/* Replaces the present line. Only what fits in one line, so that it can be erased. */
static void write_line(AskWhere where, KshellColor color, const char *text)
{
    unsigned columns = where == ASK_ON_CABLE ? cable_columns() : view_columns();
    size_t end = 0;

    if (columns == 0)
        columns = 80;
    if (*text)
        text_row(text, strlen(text), 0, columns - 1, &end);
    if (where == ASK_ON_CABLE) {
        cable_restart_line();
        cable_write(color, text, end);
    } else {
        view_restart_line();
        view_write(color, text, end);
    }
}

static bool read_key(AskWhere where, KshellKey *key)
{
    return where == ASK_ON_CABLE ? cable_read_key(key) : view_read_key(key);
}

/* Those typed until now. */
static void drop_keys(AskWhere where)
{
    KshellKey key;

    while (read_key(where, &key))
        if (key == KEY_SCRIPT) /* the rest of its line may still be coming */
            read_script_line(NULL);
}

/* The wait for the other thread. */
typedef struct {
    const char *name; /* of the work */
    AskWhere where;
    const KshellProgress *progress; /* or NULL */
    bool shows;                     /* the progress, and then keys count all the time */
    bool asking;
    uint64_t moved_us;  /* the last sign that it isn't stuck */
    uint64_t looked_us; /* at the progress */
} Waiting;

static char progress_text[LINE_BYTES + 1];

static void show_question(const Waiting *w)
{
    char text[128];

    snprintf(text, sizeof text, "%s is taking long. w waits 5 s more, c crashes the kernel to look inside",
             w->name);
    write_line(w->where, COLOR_FOUND, text);
}

/* The progress takes its place, if it shows. */
static void end_question(Waiting *w)
{
    if (w->asking)
        write_line(w->where, COLOR_NORMAL, "");
    w->asking = false;
    if (w->shows)
        kshell_show_line(progress_text);
}

static void look_at_progress(Waiting *w, uint64_t now)
{
    static char text[sizeof progress_text];

    if (!w->progress || now - w->looked_us < PROGRESS_US)
        return;
    w->looked_us = now;
    text[0] = '\0';
    w->progress->show(text, sizeof text);
    if (strcmp(text, progress_text) == 0)
        return;
    strcpy(progress_text, text);
    w->moved_us = now;
    end_question(w);
}

static void ask_if_stuck(Waiting *w, uint64_t now)
{
    if (w->asking || now - w->moved_us < STUCK_US)
        return;
    drop_keys(w->where); /* typed before the question: not an answer */
    show_question(w); /* in place of a line half typed, if a script gave the command */
    w->asking = true;
}

static bool read_waiting_key(const Waiting *w, KshellKey *key)
{
    if (w->shows)
        return view_look_key(key);
    if (!w->asking)
        return false; /* it stays for the next line */
    return read_key(w->where, key);
}

static void take_waiting_key(Waiting *w, KshellKey key)
{
    if (key == KEY_SCRIPT) {
        read_script_line(NULL); /* its letters aren't answers */
    } else if (key == KEY_NEW_SCREEN) {
        kshell_show_again();
        if (w->asking)
            show_question(w);
        else
            kshell_show_line(progress_text);
    } else if (w->shows && (key == KEY_CTRL('C') || (key == KEY_ESCAPE && w->progress->esc_cancels))) {
        w->progress->cancel();
    } else if (key == 'c' && w->asking) {
        kernel_crash("kshell: %s was stuck", w->name);
    } else if (key == 'w' && w->asking) {
        w->moved_us = time_now_us();
        end_question(w);
    }
}

/* Runs it in the other thread, and waits. After 5 s without a change, asks what to do. */
static void run_in_other_thread(void (*function)(void), const char *name, AskWhere where,
                                const KshellProgress *progress)
{
    uint64_t start = time_now_us();
    Waiting w = { .name = name, .where = where, .progress = progress,
                  .shows = progress && !from_script, .moved_us = start, .looked_us = start };
    KshellKey key;

    progress_text[0] = '\0';
    work = function;
    atomic_store(&working, true);
    thread_wake(work_thread);
    while (atomic_load(&working)) {
        uint64_t now = time_now_us();

        look_at_progress(&w, now);
        ask_if_stuck(&w, now);
        if (read_waiting_key(&w, &key))
            take_waiting_key(&w, key);
        else
            thread_sleep(w.asking || w.shows ? 10 : 100); /* the end of the work wakes it */
    }
    if (w.asking || w.shows)
        write_line(where, COLOR_NORMAL, "");
}

/* ---- The line of a script ---- */

#define SCRIPT_SILENCE_US 1000000 /* then it was a person, who pressed Ctrl-A */

/* After KEY_SCRIPT, reads the rest, without showing it. to NULL: it is dropped. False: it didn't
 * end. */
static bool read_script_line(KshellLine *to)
{
    uint64_t last_us = time_now_us();
    KshellKey key;

    if (to)
        line_set(to, "");
    while (time_now_us() - last_us < SCRIPT_SILENCE_US) {
        if (!cable_read_key(&key)) {
            kshell_wait(1);
            continue;
        }
        if (key == KEY_ENTER)
            return true;
        if (to)
            line_key(to, key);
        last_us = time_now_us();
    }
    return false;
}

/* ---- A command that goes on with keys ---- */

static void (*next_part)(void); /* of the present command, or NULL */

void kshell_then(void (*next)(void))
{
    next_part = next;
}

bool kshell_from_script(void)
{
    return from_script;
}

void kshell_work(void (*function)(void), const char *name, const KshellProgress *progress)
{
    run_in_other_thread(function, name, ASK_ON_BOTH, progress);
}

void kshell_show_line(const char *text)
{
    if (!from_script)
        write_line(ASK_ON_BOTH, COLOR_TITLE, text);
}

void kshell_drop_keys(void)
{
    drop_keys(ASK_ON_BOTH);
}

KshellKey kshell_wait_key(void)
{
    KshellKey key;

    while ((key = view_wait_key()) == KEY_SCRIPT)
        read_script_line(NULL);
    return key;
}

bool kshell_look_key(KshellKey *key, const char *text)
{
    /* With a script, a new screen waits for the line of the person, which goes there. */
    if (!(from_script ? view_read_key(key) : view_look_key(key)))
        return false;
    if (*key == KEY_NEW_SCREEN) {
        kshell_show_again();
        kshell_show_line(text);
        return false;
    }
    if (*key == KEY_SCRIPT)
        read_script_line(NULL);
    return true;
}

bool kshell_key_pressed(const char *text)
{
    KshellKey key;

    return kshell_look_key(&key, text);
}

bool kshell_confirm(const char *question)
{
    KshellKey key;

    if (from_script)
        return false;
    kshell_drop_keys(); /* typed before the question: not an answer */
    kshell_show_line(question);
    while ((key = view_wait_key()) == KEY_NEW_SCREEN) {
        kshell_show_again();
        kshell_show_line(question);
    }
    if (key == KEY_SCRIPT)
        read_script_line(NULL);
    kshell_show_line("");
    return key == 'y';
}

bool kshell_ask_line(const char *question, KshellLine *answer, bool hidden)
{
    KshellKey key;

    line_set(answer, "");
    answer->hidden = hidden;
    if (from_script)
        return false;
    kshell_drop_keys(); /* typed before the question: not an answer */
    do {
        line_show(answer, COLOR_TITLE, question);
        key = view_wait_key();
        if (key == KEY_NEW_SCREEN)
            kshell_show_again();
        else if (key == KEY_SCRIPT)
            read_script_line(NULL);
        else
            line_key(answer, key);
    } while (key != KEY_ENTER && key != KEY_ESCAPE && key != KEY_CTRL('C'));
    kshell_show_line("");
    return key == KEY_ENTER;
}

bool kshell_confirm_word(const char *question, const char *word)
{
    static KshellLine answer;
    KshellKey key;

    if (from_script)
        return false;
    kshell_drop_keys();
    line_set(&answer, "");
    do {
        line_show(&answer, COLOR_TITLE, question);
        key = view_wait_key();
        if (key == KEY_NEW_SCREEN)
            kshell_show_again();
        else if (key == KEY_SCRIPT)
            read_script_line(NULL);
        else
            line_key(&answer, key);
    } while (key != KEY_ENTER && key != KEY_CTRL('C') && key != KEY_CTRL('D') && key != KEY_SCRIPT);
    view_print(COLOR_NORMAL, "\n");
    return key == KEY_ENTER && strcmp(answer.text, word) == 0;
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
        if (key == KEY_SCRIPT) /* it only leaves: the script asks again */
            read_script_line(NULL);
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

static const char *command; /* for the other thread */

static void run_present_command(void)
{
    command_run(kshell_commands, command);
}

/* The parts of a command that go on with keys, each after the output of the one before. A script
 * gets all of it at the end. */
static void run_next_parts(void)
{
    while (next_part) {
        void (*next)(void) = next_part;

        next_part = NULL;
        if (!from_script) {
            show_output();
            output_clear();
        }
        next();
    }
}

/* From an empty output to a finished one. */
static void fill_output(const char *text)
{
    output_clear();
    command = text;
    if (part_after_crash()) {
        run_present_command();
    } else {
        char name[32];

        text += strspn(text, " ");
        snprintf(name, sizeof name, "%.*s", (int)strcspn(text, " "), text);
        run_in_other_thread(run_present_command, name, ASK_ON_BOTH, NULL);
    }
    run_next_parts();
    output_finish();
}

static void run_command(const char *text)
{
    fill_output(text);
    show_output();
}

/* After KEY_SCRIPT. Only the cable gets the answer. */
static void answer_script(void)
{
    if (!read_script_line(&script_line))
        return;
    from_script = true;
    fill_output(script_line.text);
    from_script = false;
    OutputText output = output_text();
    cable_answer(script_line.text, output.text, output.size);
    output_clear(); /* or a new screen would show it */
}

void kshell_show_version(void)
{
    uint64_t seconds = time_now_us() / 1000000;
    char text[128];

    snprintf(text, sizeof text, "\nTwo of Hearts %s, %" PRIu64 ":%02u:%02u since the start\n",
             VERSION, seconds / 3600, (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
    view_print(COLOR_TITLE, text);
}

static void show_reason(void)
{
    char text[sizeof reason];

    if (part_after_crash()) /* no locks, and the crash matters more */
        return;
    lock(&reason_lock);
    memcpy(text, reason, sizeof text);
    unlock(&reason_lock);
    if (!text[0])
        return;
    view_print(COLOR_WARNING, text);
    view_print(COLOR_WARNING, "\n");
}

static void show_title(void)
{
    kshell_show_version();
    view_print(COLOR_DIM, "The programs are paused until exit or run. help lists the commands.\n");
    show_reason();
}

/* All that a new screen lost, but the older commands. Below it comes the line being typed. */
void kshell_show_again(void)
{
    show_title();
    if (atomic_load(&working)) /* and maybe printing */
        return;
    OutputText output = output_text();
    text_show_end(output.text, output.size, view_columns(), view_rows() - 1);
}

/* ---- Typing ---- */

static TabResult tab_result;

static void complete_line(void)
{
    tab_result = command_complete(kshell_commands, &line);
}

static void list_candidates(void)
{
    command_list(kshell_commands, &line);
}

/* In the other thread, since a folder may get stuck. */
static void run_tab(void (*function)(void))
{
    if (part_after_crash())
        function();
    else
        run_in_other_thread(function, "Tab", ASK_ON_BOTH, NULL);
}

/* A second Tab, when the first could add nothing, shows what the word may be. */
static void press_tab(bool again)
{
    run_tab(complete_line);
    if (tab_result == TAB_CHANGED)
        history_changed(&history);
    if (tab_result != TAB_SEVERAL || !again)
        return;
    output_clear();
    run_tab(list_candidates);
    view_print(COLOR_NORMAL, "\n");
    show_output();
}

static KshellKey first_key; /* of the next line, pressed before its prompt; 0: none */

static KshellKey wait_line_key(void)
{
    KshellKey key = first_key;

    first_key = 0;
    return key ? key : view_wait_key();
}

static void clear_view(void)
{
    view_clear();
    output_clear(); /* or a new screen would show it */
}

/* Ctrl-D in an empty line is as the command exit. False if a script closed kshell meanwhile. */
static bool read_line(void)
{
    KshellKey key = 0, before;

    line_set(&line, "");
    for (;;) {
        /* Red: the kernel is dead. */
        line_show(&line, part_after_crash() ? COLOR_ERROR : COLOR_PROMPT,
                  path_prompt(view_columns()));
        before = key;
        key = wait_line_key();
        if (key == KEY_ENTER)
            break;
        if (key == KEY_CTRL('D') && line.size == 0)
            break;
        if (key == KEY_UP)
            history_up(&history, &line);
        else if (key == KEY_DOWN)
            history_down(&history, &line);
        else if (key == KEY_NEW_SCREEN)
            kshell_show_again();
        else if (key == KEY_CTRL('L'))
            clear_view();
        else if (key == KEY_SCRIPT)
            answer_script();
        else if (key == KEY_TAB)
            press_tab(before == KEY_TAB);
        else if (line_key(&line, key))
            history_changed(&history);
        if (closing)
            return false;
    }
    view_print(COLOR_NORMAL, "\n");
    if (key == KEY_ENTER)
        history_add(&history, line.text);
    else
        line_set(&line, "exit");
    return true;
}

/* ---- */

void kshell_run(void (*show)(void))
{
    from_script = false; /* a crash may have come during its command */
    show();
    history_changed(&history);
    run_command("check");
    closing = false;
    if (!part_after_crash())
        first_key = kshell_wait_keyboard();
    while (!closing) {
        if (read_line())
            run_command(line.text);
    }
}

static void open_all(void)
{
    processes_pause();
    view_open();
}

static void close_all(void)
{
    view_close();
    lock(&reason_lock);
    atomic_store(&asked, false); /* what was asked while it was open; from here on it counts */
    reason[0] = '\0';
    unlock(&reason_lock);
    log_set_console(true);
    processes_resume();
}

static void run_session(void)
{
    log_set_console(false);
    pc_link_pause();
    cable_open(); /* in this thread, the only one that reads the cable */
    run_in_other_thread(open_all, "opening", ASK_ON_CABLE, NULL);
    kshell_run(show_title);
    run_in_other_thread(close_all, "closing", ASK_ON_CABLE, NULL);
    pc_link_resume();
}

/* Until somebody asks for kshell. */
static void wait_asked(void)
{
    while (!atomic_load(&asked))
        thread_sleep(FOREVER);
}

static void run_kshell(void *arg)
{
    (void)arg;
    atomic_store(&kshell_thread, thread_self()); /* kshell_init may not have done it yet */
    for (;;) {
        wait_asked();
        run_session();
    }
}

void kshell_init(void)
{
    lock_init(&reason_lock);
    view_prepare();
    work_thread = thread_create("kshell-work", run_work, NULL, KSHELL_WORK_STACK_SIZE,
                                PRIORITY_HIGH);
    if (!work_thread ||
        !thread_create("kshell", run_kshell, NULL, KSHELL_STACK_SIZE, PRIORITY_HIGH))
        kernel_crash("cannot create kshell's threads");
}
