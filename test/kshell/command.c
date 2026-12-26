/* Words, running commands, and Tab, with commands of its own. */
#include "internal.h"
#include "kernel.h"
#include "test.h"

/* ---- Words ---- */

static void check_words(const char *text, unsigned count, const char *const *wanted, int line)
{
    static char copy[LINE_BYTES + 1];
    static char *words[MAX_WORDS];
    unsigned got = 99;

    strcpy(copy, text);
    test_check(split_words(copy, words, &got), __FILE__, line, "split_words");
    test_check(got == count, __FILE__, line, "the right number of words");
    for (unsigned i = 0; i < count && i < got; i++)
        test_check(strcmp(words[i], wanted[i]) == 0, __FILE__, line, "the right word");
}

#define WORDS(text, ...) \
    check_words(text, sizeof((const char *[]){ __VA_ARGS__ }) / sizeof(char *), \
                (const char *[]){ __VA_ARGS__ }, __LINE__)

static void test_words(void)
{
    char *words[MAX_WORDS];
    unsigned count;

    check_words("", 0, NULL, __LINE__);
    check_words("   ", 0, NULL, __LINE__);
    WORDS("one", "one");
    WORDS("  one   two ", "one", "two");
    WORDS("a b c", "a", "b", "c");
    WORDS("say \"two words\" x", "say", "two words", "x");
    WORDS("\"\" x", "", "x");
    WORDS("x \"\"", "x", "");
    WORDS("a\"b c\"d e", "ab cd", "e");
    WORDS("\"say \\\"hi\\\"\"", "say \"hi\"");
    WORDS("a\\b \"c\\d\"", "a\\b", "c\\d");
    CHECK(!split_words((char[]){ "a \"b c" }, words, &count));
    CHECK(!split_words((char[]){ "a \"" }, words, &count));
    CHECK(!split_words((char[]){ "\"a\\\"" }, words, &count));

    static char longest[LINE_BYTES + 1];
    for (int i = 0; i < LINE_BYTES; i++)
        longest[i] = i % 2 ? ' ' : 'a';
    CHECK(split_words(longest, words, &count) && count == MAX_WORDS);
}

/* ---- Commands ---- */

static void run_show(unsigned count, char **words)
{
    kshell_print(COLOR_NORMAL, "%u:", count);
    for (unsigned i = 0; i < count; i++)
        kshell_print(COLOR_NORMAL, " %s", words[i]);
}

static const char *complete_show(unsigned count, char **words, unsigned n)
{
    static const char *const first[] = { "sound", "sd", "network", NULL };
    static const char *const second[] = { "volume", NULL };

    return count == 1 ? first[n] : count == 2 && strcmp(words[0], "sound") == 0 ? second[n] : NULL;
}

static const KshellCommand some[] = {
    { "none", "", "", true, run_show, NULL },
    { "show", "[PART] [VALUE]", "", true, run_show, complete_show },
    { 0 },
};
static const KshellCommand others[] = {
    { "shout", "ADDRESS BYTE...", "", true, run_show, NULL },
    { "any", "[WORD...]", "", true, run_show, NULL },
    { 0 },
};
static const KshellCommand *const tables[] = { some, others, NULL };

static void check_run(CommandTables from, const char *line, const char *wanted)
{
    static char text[1024];
    size_t size = 0;

    output_clear();
    command_run(from, line);
    OutputText output = output_text();
    for (size_t i = 0; i < output.size && size < sizeof text - 1; i++)
        if (!is_color_mark(output.text[i]))
            text[size++] = output.text[i];
    text[size] = '\0';
    CHECK(strstr(text, wanted) == text && (*wanted || size == 0));
}

static void test_run(void)
{
    check_run(tables, "", "");
    check_run(tables, "  ", "");
    check_run(tables, "none", "0:");
    check_run(tables, " show a \"b c\" ", "2: a b c");
    check_run(tables, "show", "0:");
    check_run(tables, "show 1 2 3", "usage: show [PART] [VALUE]\n");
    check_run(tables, "none 1", "usage: none\n");
    check_run(tables, "shout 1", "usage: shout ADDRESS BYTE...\n");
    check_run(tables, "shout 1 2", "2: 1 2");
    check_run(tables, "shout 1 2 3 4", "4: 1 2 3 4");
    check_run(tables, "any", "0:");
    check_run(tables, "any 1 2 3", "3: 1 2 3");
    check_run(tables, "sho", "sho: no such command; help lists them\n");
    check_run(tables, "show \"a", "a \" is missing at the end\n");

    check_run(kshell_commands, "help", "help [NAME]                 lists the commands");
    check_run(kshell_commands, "help log", "usage: log\nshows the kernel's log\n");
    check_run(kshell_commands, "help x", "x: no such command");
}

/* ---- Tab ---- */

/* The cursor is where the "|" is, before and after. several: what the second Tab would list. */
static void check_tab(const char *before, const char *after, const char *several)
{
    static KshellLine line;
    static char text[LINE_BYTES + 1], got[LINE_BYTES + 2];
    size_t cursor = strcspn(before, "|");

    snprintf(text, sizeof text, "%.*s%s", (int)cursor, before, before + cursor + 1);
    line_set(&line, text);
    line.cursor = cursor;
    CHECK(command_complete(tables, &line) == (several != NULL));
    snprintf(got, sizeof got, "%.*s|%s", (int)line.cursor, line.text, line.text + line.cursor);
    CHECK(strcmp(got, after) == 0);
    if (several) {
        output_clear();
        command_list(tables, &line);
        OutputText output = output_text();
        CHECK(output.size == strlen(several) && memcmp(output.text, several, output.size) == 0);
    }
}

static void test_tab(void)
{
    static char longest[LINE_BYTES + 2];

    check_tab("n|", "none |", NULL);
    check_tab("none|", "none |", NULL);
    check_tab("s|", "sho|", NULL); /* the common part */
    check_tab("sho|", "sho|", "show  shout  \n");
    check_tab("|", "|", "none  show  shout  any  \n");
    check_tab("x|", "x|", NULL);
    check_tab("  n|", "  none |", NULL);
    check_tab("n| x", "none | x", NULL);

    check_tab("show |", "show |", "sound  sd  network  \n");
    check_tab("show s|", "show s|", "sound  sd  \n");
    check_tab("show so|", "show sound |", NULL);
    check_tab("show so|x", "show sound |x", NULL);
    check_tab("show sound |", "show sound volume |", NULL);
    check_tab("show \"sound\" v|", "show \"sound\" volume |", NULL);
    check_tab("show sd |", "show sd |", NULL);
    check_tab("show sound volume |", "show sound volume |", NULL);
    check_tab("none |", "none |", NULL);
    check_tab("other |", "other |", NULL);
    check_tab("show \"so|", "show \"so|", NULL); /* quotes are left alone */
    check_tab("show \"so\"|", "show \"so\"|", NULL);

    /* No room for the rest. */
    memset(longest, ' ', LINE_BYTES);
    memcpy(longest + LINE_BYTES - 2, "n|", 2);
    longest[LINE_BYTES] = 'x';
    longest[LINE_BYTES + 1] = '\0';
    check_tab(longest, longest, NULL);
}

void kernel_main(void)
{
    test_words();
    test_run();
    test_tab();
    test_end();
}
