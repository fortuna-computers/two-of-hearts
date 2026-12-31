/* How much stack kshell needs: after a crash it runs on what is left of the crashed thread's. */
#include "../kernel/look-tests.h"

#include "format-card.h"
#include "internal.h"
#include "kernel.h"
#include "part.h"
#include "resolver.h"
#include "test.h"

#define MOST (8 * 1024)

static unsigned number = 5;
static const Value values[] = {
    { "number", VALUE_UNSIGNED, &number, .help = "a number", .max = 9, .normal_max = 4,
      .writable = true },
    { 0 },
};
static Part part = { .name = "part", .values = values };

static void run_nothing(void)
{
}

static void run_commands(void)
{
    static const char *const lines[] = {
        "help", "check", "show", "show part", "show part.number", "set part.number 3",
        "set part.number 30", "do part", "ps", "ps 1", "tasks", "heap", "ram 0", "wram 0 1", "log", "nonsense",
        "format sd fat32",
    };

    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        output_clear();
        command_run(kshell_commands, lines[i]);
        output_finish();
    }
}

static Error read_zeros(Sectors *s, uint64_t sector, uint32_t count, void *to)
{
    (void)s;
    (void)sector;
    memset(to, 0, (size_t)count * SECTOR_SIZE);
    return OK;
}

static Error write_nowhere(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    (void)s;
    (void)sector;
    (void)count;
    (void)from;
    return OK;
}

static Error flush_nothing(Sectors *s)
{
    (void)s;
    return OK;
}

/* What the command "format" does after the question; without a card it doesn't come so far. */
static void format_cards(void)
{
    static uint8_t work[4096];
    Sectors card = { .count = 131072, .read = read_zeros, .write = write_nowhere,
                     .flush = flush_nothing };

    CHECK(format_card(&card, FORMAT_FAT32, 1, work, sizeof work) == OK);
    CHECK(format_card(&card, FORMAT_EXFAT, 1, work, sizeof work) == OK);
}

/* Those that only work before a crash, in a thread of their own. */
static void use_folders(void)
{
    static const char *const lines[] = { "cd /tmp", "ls", "ls /", "ls none", "cd" };
    static KshellLine line;

    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        output_clear();
        command_run(kshell_commands, lines[i]);
        output_finish();
    }
    line_set(&line, "ls /t");
    CHECK(command_complete(kshell_commands, &line) == TAB_CHANGED);
}

/* What the loop of kshell does with keys and output, on the cable. */
static void use_screen(void)
{
    static KshellLine line;
    static Less less;

    line_set(&line, "");
    line_insert(&line, "sho", 3);
    command_complete(kshell_commands, &line);
    line_show(&line, COLOR_TITLE, "kshell> ");
    output_clear();
    command_run(kshell_commands, "help");
    output_finish();
    OutputText output = output_text();
    text_show(output.text, 0, output.size);
    less_open(&less, output.text, output.size, 40, 6, true);
    less_key(&less, '/');
    less_key(&less, 'a');
    less_key(&less, KEY_ENTER);
    less_show(&less);
}

/* The editor, which only works before a crash. */
static void use_editor(void)
{
    static Editor editor;

    editor_open(&editor, "notes.txt", NULL, 0, 40, 6);
    editor_key(&editor, 'a');
    editor_key(&editor, KEY_ENTER);
    editor_key(&editor, KEY_CTRL('K'));
    editor_key(&editor, KEY_CTRL('U'));
    editor_key(&editor, KEY_CTRL('F'));
    editor_key(&editor, 'a');
    editor_show(&editor);
    editor_key(&editor, KEY_ENTER);
    editor_show(&editor);
    CHECK(editor.size == 2 && editor.cursor == 0);
    editor_close(&editor);
}

typedef struct {
    void (*run)(void);
    atomic_bool over, released;
} Work;

static void run_work(void *arg)
{
    Work *w = arg;

    w->run();
    atomic_store(&w->over, true);
    while (!atomic_load(&w->released))
        thread_sleep(1);
    atomic_store(&w->over, false); /* the last use of w */
}

/* The most stack that a thread uses for this. */
static size_t measure(void (*run)(void))
{
    static ThreadInfo list[64];
    Work w = { .run = run };
    size_t used = 0;
    Thread *t = thread_create("measured", run_work, &w, 16 * 1024, PRIORITY_NORMAL);

    CHECK(t != NULL);
    while (t && !atomic_load(&w.over))
        thread_sleep(1);
    size_t count = threads_list(list, 64);
    for (size_t i = 0; i < count && i < 64; i++)
        if (t && list[i].thread == t)
            used = list[i].stack_used;
    atomic_store(&w.released, true);
    while (t && atomic_load(&w.over))
        thread_sleep(1);
    return used;
}

void kernel_main(void)
{
    char text[180];

    Started holder; /* for ps: it waits for things and locks */

    look_tests_init();
    start_holder(&holder);
    part_register(&part);
    view_prepare();
    size_t nothing = measure(run_nothing);
    size_t commands = measure(run_commands), screen = measure(use_screen);
    size_t folders = measure(use_folders), editor = measure(use_editor);
    size_t format = measure(format_cards);

    snprintf(text, sizeof text,
             "\nstack: %zu for nothing, %zu for commands, %zu for the screen, %zu for folders, "
             "%zu for the editor, %zu for formatting\n",
             nothing, commands, screen, folders, editor, format);
    test_print(text);
    CHECK(nothing > 0 && commands > nothing && screen > nothing);
    CHECK(commands < nothing + MOST && screen < nothing + MOST);
    CHECK(format >= nothing && format + (screen - nothing) < nothing + MOST); /* it shows how far it is */
    CHECK(folders < KSHELL_WORK_STACK_SIZE / 4 * 3);
    CHECK(editor > nothing && editor < KSHELL_STACK_SIZE / 4 * 3);
    CHECK(process_end(holder.number) == OK);
    wait_end(&holder);
    test_end();
}
