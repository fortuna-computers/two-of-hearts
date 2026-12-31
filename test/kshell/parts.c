/* The commands on parts: "show", "set", "do" and "check", with fake drivers and modules. */
#include "part.h"

#include "driver.h"
#include "kshell/output.h"

/* ---- A module with all kinds of values ---- */

typedef struct Item Item;
struct Item {
    unsigned number;
    int kind;
    Item *next;
};

static Lock module_lock;
static unsigned volume = 40, level = 5, gaps = 3;
static int mode;
static bool mute;
static char title[16] = "two words";
static Item *items;

static Error change_volume(const ValueData *data)
{
    if (data->unsigned_number == 13)
        return ERROR_NO_ANSWER;
    lock(&module_lock);
    volume = (unsigned)data->unsigned_number / 10 * 10; /* it does what it can */
    unlock(&module_lock);
    return OK;
}

static Error change_title(const ValueData *data)
{
    if (strlen(data->text) >= sizeof title)
        return ERROR_BAD_REQUEST;
    lock(&module_lock);
    strcpy(title, data->text);
    unlock(&module_lock);
    return OK;
}

static const char *const kind_names[] = { "tcp", "udp", NULL };
static const char *const mode_names[] = { "slow", "fast", "faster", NULL };

static const Value item_values[] = {
    { "number", VALUE_UNSIGNED, .offset = offsetof(Item, number) },
    { "kind", VALUE_NAMED, .offset = offsetof(Item, kind), .names = kind_names },
    { 0 },
};

static const Value module_values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .change = change_volume,
      .help = "in percent" },
    { "level", VALUE_UNSIGNED, &level, .min = 2, .max = 9, .writable = true, .normal_min = 3,
      .normal_max = 8 },
    { "mode", VALUE_NAMED, &mode, .names = mode_names, .writable = true },
    { "mute", VALUE_BOOL, &mute, .writable = true },
    { "title", VALUE_TEXT, title, .change = change_title },
    { "gaps", VALUE_UNSIGNED, &gaps, .normal_max = 100, .help = "pieces that were missing" },
    { "items", VALUE_LIST, &items, .next = offsetof(Item, next), .item = item_values,
      .help = "what is open" },
    { 0 },
};

static Error play_tone(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    CHECK(strcmp(part->name, "module") == 0);
    if (arguments[0].unsigned_number == 13) {
        snprintf(answer, size, "the tone stopped");
        return ERROR_NO_ANSWER;
    }
    if (arguments[0].unsigned_number == 14)
        return ERROR_NO_ANSWER;
    snprintf(answer, size, "played %u %s", (unsigned)arguments[0].unsigned_number,
             mode_names[arguments[1].number]);
    return OK;
}

static Error do_nothing(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return OK;
}

static const Value tone_arguments[] = {
    { "frequency", VALUE_UNSIGNED, .min = 10, .max = 20000 },
    { "how", VALUE_NAMED, .names = mode_names },
    { 0 },
};

static const Action module_actions[] = {
    { "tone", tone_arguments, "plays a test tone", .run = play_tone },
    { "nothing", .run = do_nothing },
    { 0 },
};

static Part module = {
    .name = "module", .lock = &module_lock, .values = module_values, .actions = module_actions
};
/* Its name is as long as pc-link, so that the columns are the same with and without that part. */
static Part bare = { .name = "without" };

/* ---- The drivers ---- */

static bool broken = true;
static unsigned speed = 1;

static Error start_good(void)
{
    return OK;
}

static Error start_bad(void)
{
    return broken ? ERROR_NO_ANSWER : OK;
}

static void stop(void)
{
}

static const Value good_values[] = {
    { "speed", VALUE_UNSIGNED, &speed, .writable = true },
    { 0 },
};

static Driver good = {
    .part = { .name = "good", .values = good_values }, .start = start_good, .stop = stop
};
static Driver bad = { .part = { .name = "bad", .values = good_values }, .start = start_bad,
                      .stop = stop };
static Driver above = { .part = { .name = "above" }, .uses = &bad, .start = start_good,
                        .stop = stop };
static Driver *const list[] = { &good, &bad, &above, NULL };

static uint64_t minutes_ago(unsigned minutes)
{
    return time_now_us() - minutes * 60 * 1000000ull;
}

/* ---- show ---- */

static void test_show_all(void)
{
    good.part.counts = (PartCounts){ 40, 41, ERROR_DISK_DAMAGED, minutes_ago(3) };
    bad.part.counts.last_error_us = minutes_ago(2);
    PRINTS("show",
           "good     working        40 errors     41 restarts  last: disk damaged there, 3 min ago\n"
           "!bad      failed          1 error       0 restarts  why: not answering"
           "  last: not answering, 2 min ago\n"
           "!above    failed          0 errors      0 restarts  why: bad failed\n"
           "module   working         0 errors      0 restarts\n"
           "without  working         0 errors      0 restarts\n");
    /* A part that works, one with errors and restarts, one that failed. */
    CHECK(COLOR_OF("module ") == COLOR_NAME && COLOR_OF("working") == COLOR_GOOD);
    CHECK(COLOR_OF("    40 errors") == COLOR_WARNING && COLOR_OF("   41 restarts") == COLOR_WARNING);
    CHECK(COLOR_OF("last: disk") == COLOR_WARNING);
    CHECK(COLOR_OF("bad ") == COLOR_ERROR && COLOR_OF("failed") == COLOR_ERROR);
    good.part.counts = (PartCounts){ 0 };
    PRINTS("show", NULL); /* the first counts are those of good, now zero */
    CHECK(COLOR_OF("    0 errors") == COLOR_NORMAL && COLOR_OF("    0 restarts") == COLOR_NORMAL);
}

#define COMMON_ROWS                                               \
    "  state            working\n"                                \
    "  error            ok       why it failed\n"                 \
    "  errors           0        its own faults since the computer started\n" \
    "  restarts         0\n"                                      \
    "  last_error       ok\n"                                     \
    "  last_error_time  never\n"

static void test_show_one(void)
{
    static Item second = { 8, 1, NULL }, first = { 7, 0, &second };

    PRINTS("show without", COMMON_ROWS);
    PRINTS("show good", "* speed            1\n"
                        COMMON_ROWS
                        "  devices          0 items  what it found\n"
                        "\n"
                        "  do good restart  also one that has failed, and those that use it\n");
    items = &first;
    level = 9;
    gaps = 101;
    PRINTS("show module",
           "* volume           40         in percent\n"
           "!* level            9          normally from 3 to 8\n"
           "* mode             slow\n"
           "* mute             no\n"
           "* title            two words\n"
           "!  gaps             101        normally at most 100; pieces that were missing\n"
           "  items            2 items    what is open\n"
           "      number 7, kind tcp\n"
           "      number 8, kind udp\n"
           "  state            working\n"
           "  error            ok         why it failed\n"
           "  errors           0          its own faults since the computer started\n"
           "  restarts         0\n"
           "  last_error       ok\n"
           "  last_error_time  never\n"
           "\n"
           "  do module tone FREQUENCY HOW  plays a test tone\n"
           "  do module nothing\n");
    CHECK(COLOR_OF("volume") == COLOR_NAME && COLOR_OF("items") == COLOR_NAME);
    CHECK(COLOR_OF("tone") == COLOR_NAME && COLOR_OF("in percent") == COLOR_NORMAL);
    CHECK(COLOR_OF("level") == COLOR_ERROR && COLOR_OF("normally from") == COLOR_ERROR);
    level = 5;
    gaps = 3;
    items = NULL;
}

static void test_show_value(void)
{
    static Item one = { 7, 0, NULL };

    PRINTS("show module.volume", "* volume  40  in percent\n"
                                 "  it can be set to a number from 0 to 100\n");
    PRINTS("show module.level", "* level  5\n"
                                "  it can be set to a number from 2 to 9\n"
                                "  normally from 3 to 8\n");
    PRINTS("show module.mode", "* mode  slow\n"
                               "  it can be set to one of: slow fast faster\n");
    PRINTS("show module.mute", "* mute  no\n  it can be set to yes or no\n");
    PRINTS("show module.gaps", "  gaps  3  pieces that were missing\n"
                               "  it can't be set\n"
                               "  normally at most 100\n");
    PRINTS("show module.items", "  items  0 items  what is open\n");
    items = &one;
    PRINTS("show module.items", "  items  1 item  what is open\n      number 7, kind tcp\n");

    one.next = &one;
    PRINTS("show module.items", NULL);
    CHECK(printed("  items  more than 1000 items  what is open\n      number 7, kind tcp\n"));
    CHECK(printed("kind tcp\n      (it stops here, after 1000)\n"));
    CHECK(text_count_rows(last_output.text, last_output.size, 80) == 1002);
    items = NULL;

    PRINTS("show other", "!other: no such driver or module; show lists them\n");
    PRINTS("show other.volume", "!other: no such driver or module; show lists them\n");
    PRINTS("show mod", "!mod: no such driver or module; show lists them\n");
    PRINTS("show module.vol", "!module has no value \"vol\"; show module lists them\n");
    PRINTS("show module.", "!module has no value \"\"; show module lists them\n");
    PRINTS("show module volume", "!usage: show [PART[.VALUE]]\n");
}

/* ---- set ---- */

static void test_set(void)
{
    PRINTS("set module.volume 57", "module.volume is 50\n"); /* read again */
    CHECK(volume == 50);
    PRINTS("set module.volume 101", "!module.volume must be a number from 0 to 100\n");
    PRINTS("set module.volume -1", "!module.volume must be a number from 0 to 100\n");
    PRINTS("set module.volume loud", "!module.volume must be a number from 0 to 100\n");
    PRINTS("set module.volume 13", "!module.volume wasn't set: not answering\n");
    CHECK(volume == 50);
    PRINTS("set module.mode fast", "module.mode is fast\n");
    CHECK(mode == 1);
    PRINTS("set module.mode 1", "!module.mode must be one of: slow fast faster\n");
    PRINTS("set module.mute yes", "module.mute is yes\n");
    PRINTS("set module.mute maybe", "!module.mute must be yes or no\n");
    mode = 0;
    mute = false;
    PRINTS("set module.title \"a b c\"", "module.title is a b c\n");
    PRINTS("set module.title a b c", "!a text with spaces goes between quotes\n");
    PRINTS("set module.gaps 1", "!module.gaps can't be set\n");
    PRINTS("set module.items 1", "!module.items can't be set\n");
    PRINTS("set module.state failed", "!module.state can't be set\n");
    PRINTS("set good.speed 5", "good.speed is 5\n");
    PRINTS("set bad.speed 6", "!bad.speed wasn't set: the driver isn't working\n");
    CHECK(speed == 5);

    PRINTS("set module 1", "!which value of module? show module lists them\n");
    PRINTS("set module.vol 1", "!module has no value \"vol\"; show module lists them\n");
    PRINTS("set other.volume 1", "!other: no such driver or module; show lists them\n"
                                     "!a path needs a /, such as ./other.volume\n");
    PRINTS("set module.volume", "!usage: set PART.VALUE|PATH TEXT...\n");
    PRINTS("set /settings/audio 40", "!usage: set PATH KEY VALUE\n");
    PRINTS("set /settings/audio title a b", "!a text with spaces goes between quotes\n");
}

/* ---- do ---- */

static void test_do(void)
{
    PRINTS("do module tone 440 fast", "played 440 fast\n");
    PRINTS("do module nothing", "ok\n");
    PRINTS("do module tone 13 fast", "!not answering: the tone stopped\n");
    PRINTS("do module tone 14 fast", "!not answering\n");
    PRINTS("do module tone 5 fast",
           "!bad request: frequency must be a number from 10 to 20000\n");
    PRINTS("do module tone 440 loud", "!bad request: how must be one of: slow fast faster\n");
    PRINTS("do module tone 440",
           "!bad request: tone needs 2 arguments, not 1: frequency, how\n");
    PRINTS("do module", "  do module tone FREQUENCY HOW  plays a test tone\n"
                        "  do module nothing\n");
    PRINTS("do good", "  do good restart  also one that has failed, and those that use it\n");
    PRINTS("do without", "without has no actions\n");
    PRINTS("do module sing", "!module has no action \"sing\"; do module lists them\n");
    PRINTS("do without restart", "!without has no action \"restart\"; do without lists them\n");
    PRINTS("do other restart", "!other: no such driver or module; show lists them\n");
    PRINTS("do good.restart", "!an action goes after a space: do good restart\n");
    PRINTS("do", "!usage: do PART [ACTION] [WORD...]\n");

    PRINTS("do good restart", "ok\n");
    CHECK(good.part.counts.restarts == 1);
    PRINTS("do bad restart", "!not answering\n");
}

/* ---- check ---- */

static void use_stack(const volatile char *top, size_t size)
{
    volatile char here[128];

    here[0] = 0;
    if ((size_t)(top - here) < size)
        use_stack(top, size);
    here[1] = here[0]; /* or the compiler would make a loop of it */
}

static atomic_bool deep_ready, deep_can_end, deep_ended;

static bool find_self(ThreadInfo *info)
{
    static ThreadInfo threads[64];
    size_t count = threads_list(threads, 64);

    for (size_t i = 0; i < count && i < 64; i++)
        if (threads[i].thread == thread_self()) {
            *info = threads[i];
            return true;
        }
    return false;
}

static void run_deep(void *arg)
{
    volatile char top = 0;
    ThreadInfo info = { 0 };

    (void)arg;
    CHECK(find_self(&info));
    use_stack(&top, info.stack / 100 * 92);
    atomic_store(&deep_ready, true);
    while (!atomic_load(&deep_can_end))
        thread_sleep(1);
    atomic_store(&deep_ended, true);
}

static void test_check_stack(void)
{
    CHECK(thread_create("deep", run_deep, NULL, 16 * 1024, PRIORITY_NORMAL) != NULL);
    while (!atomic_load(&deep_ready))
        thread_sleep(1);
    PRINTS("check", NULL);
    CHECK(printed("thread deep: 9") && printed("% of its stack used, "));
    CHECK(text_count_rows(last_output.text, last_output.size, 200) == 1);
    PRINTS("tasks", NULL);
    CHECK(COLOR_OF("deep ") == COLOR_NAME);
    CHECK(color_at_line_end("deep ") == COLOR_ERROR);
    atomic_store(&deep_can_end, true);
    while (!atomic_load(&deep_ended))
        thread_sleep(1);
    thread_sleep(50); /* its stack is given back */
}

static void test_check_memory(void)
{
    void *pieces[64];
    unsigned count = 0;
    MemInfo info;

    for (mem_info(&info); info.free >= 1024 * 1024 && count < 64; mem_info(&info)) {
        size_t most = info.free - 512 * 1024;

        /* Less than the largest piece: the heap needs some of it for itself. */
        pieces[count] = mem_alloc(most < info.largest / 8 * 7 ? most : info.largest / 8 * 7);
        CHECK(pieces[count] != NULL);
        if (!pieces[count])
            break;
        count++;
    }
    PRINTS("check", NULL);
    CHECK(printed("memory: ") && printed(" KB free, normally at least 1024\n"));
    CHECK(text_count_rows(last_output.text, last_output.size, 200) == 1);
    while (count > 0)
        mem_free(pieces[--count]);
}

static void test_what_looks_wrong(void)
{
    bad.part.counts.last_error_us = minutes_ago(2);
    level = 2;
    PRINTS("check", "!module: level is 2, normally from 3 to 8\n"
                    "!bad: failed: not answering\n"
                    "!bad: error 2 min ago: not answering (2 since the computer started)\n"
                    "!above: failed: bad failed\n");
    level = 5;
    broken = false;
    PRINTS("do bad restart", "ok\n");
    PRINTS("check",
           "!bad: error 2 min ago: not answering (2 since the computer started)\n");
    bad.part.counts.last_error_us = minutes_ago(11);
    PRINTS("check", "Nothing looks wrong.\n");
    CHECK(COLOR_OF("Nothing") == COLOR_GOOD);
    test_check_stack();
    test_check_memory();
    PRINTS("check", "Nothing looks wrong.\n");
}

/* ---- Tab ---- */

/* From a list of names, as remove_link_line does from lines. */
static void remove_link_name(char *text)
{
    static const char name[] = "pc-link  ";
    char *start = strstr(text, name);

    if (start)
        memmove(start, start + strlen(name), strlen(start + strlen(name)) + 1);
}

/* several: what the second Tab would list. */
static void check_tab(const char *before, const char *after, const char *several, int number)
{
    static KshellLine line;

    line_set(&line, before);
    TabResult result = command_complete(kshell_commands, &line);
    test_check((result == TAB_SEVERAL) == (several != NULL), __FILE__, number, "several");
    test_check(strcmp(line.text, after) == 0, __FILE__, number, line.text);
    if (!several)
        return;
    output_clear();
    command_list(kshell_commands, &line);
    OutputText output = output_text();
    char list[512];
    snprintf(list, sizeof list, "%.*s", (int)output.size, output.text);
    remove_link_name(list);
    test_check(strcmp(list, several) == 0, __FILE__, number, "the list");
}

#define TAB(before, after, several) check_tab(before, after, several, __LINE__)

static void test_tab(void)
{
    TAB("show ", "show ", "good  bad  above  module  without  \n");
    TAB("show m", "show module ", NULL);
    TAB("show module.", "show module.", "module.volume  module.level  module.mode  module.mute  "
        "module.title  module.gaps  module.items  module.state  module.error  module.errors  "
        "module.restarts  module.last_error  module.last_error_time  \n");
    TAB("show module.v", "show module.volume ", NULL);
    TAB("show module volume", "show module volume", NULL);
    TAB("show other.", "show other.", NULL);

    TAB("set ", "set ", "good.  bad.  module.  \n");
    TAB("set m", "set module.", NULL);
    TAB("set module.g", "set module.g", NULL); /* it can't be changed */
    TAB("set module.m", "set module.m", "module.mode  module.mute  \n");
    TAB("set module.mode ", "set module.mode ", "slow  fast  faster  \n");
    TAB("set module.mode s", "set module.mode slow ", NULL);
    TAB("set module.mute ", "set module.mute ", "yes  no  \n");
    TAB("set module.volume ", "set module.volume ", NULL);
    TAB("set module.state ", "set module.state ", NULL);
    TAB("set module.mode slow ", "set module.mode slow ", NULL);

    TAB("do ", "do ", "good  bad  above  module  without  \n");
    TAB("do g", "do good ", NULL);
    TAB("do good ", "do good restart ", NULL);
    TAB("do module ", "do module ", "tone  nothing  \n");
    TAB("do module tone ", "do module tone ", NULL); /* a number */
    TAB("do module tone 440 ", "do module tone 440 ", "slow  fast  faster  \n");
    TAB("do module tone 440 slow ", "do module tone 440 slow ", NULL);
    TAB("do module nothing ", "do module nothing ", NULL);
    TAB("do module sing ", "do module sing ", NULL);
    TAB("do other ", "do other ", NULL);
    TAB("che", "check ", NULL);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    part_register(&module);
    part_register(&bare);
    drivers_start(list);

    test_show_all();
    test_show_one();
    test_show_value();
    test_set();
    test_do();
    test_what_looks_wrong();
    test_tab();
    test_end();
}
