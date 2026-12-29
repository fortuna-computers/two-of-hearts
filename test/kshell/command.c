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

/* Paths: what comes after "to " depends on the folder of the word, as with those of path.c. */
static const char *complete_to(unsigned count, char **words, unsigned n)
{
    static const char *const names[] = {
        "disk/", "my a", "my b", "one file", "say \"hi\"", "end\\", "an end\\", "plain", NULL
    };
    static const char *const in_disk[] = { "disk/song", "disk/two songs/", "disk/x y/", NULL };
    static char longest[LINE_BYTES + 100];
    static const char *const in_long[] = { longest, NULL };

    memset(longest, 'z', sizeof longest - 1);
    longest[0] = 'L';
    if (count != 1)
        return NULL;
    return words[0][0] == 'L' ? in_long[n] : strncmp(words[0], "disk/", 5) == 0 ? in_disk[n] :
                                                                                 names[n];
}

static const KshellCommand others[] = {
    { "to", "PATH", "", true, run_show, complete_to },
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

    check_run(kshell_commands, "help", "help [NAME]                  lists the commands");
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
    CHECK(command_complete(tables, &line) ==
          (several ? TAB_SEVERAL : strcmp(before, after) ? TAB_CHANGED : TAB_NOTHING));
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
    check_tab("|", "|", "none  show  to  shout  any  \n");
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
    check_tab("show \"so|", "show \"sound\" |", NULL); /* who typed quotes keeps them */
    check_tab("show \"so\"|", "show \"sound\" |", NULL);
    check_tab("show \"s|", "show \"s|", "sound  sd  \n");

    /* No room for the rest. */
    memset(longest, ' ', LINE_BYTES);
    memcpy(longest + LINE_BYTES - 2, "n|", 2);
    longest[LINE_BYTES] = 'x';
    longest[LINE_BYTES + 1] = '\0';
    check_tab(longest, longest, NULL);
}

/* Words that need quotes, and folders. */
static void test_tab_quotes(void)
{
    char long_line[LINE_BYTES + 2], wanted[LINE_BYTES + 2];

    check_tab("to d|", "to disk/|", NULL); /* no space after a folder */
    check_tab("to disk/|", "to disk/|", "disk/song  disk/two songs/  disk/x y/  \n");
    check_tab("to disk/s|", "to disk/song |", NULL);
    check_tab("to disk/t|", "to \"disk/two songs/|", NULL);
    check_tab("to \"disk/x|", "to \"disk/x y/|", NULL);
    check_tab("to \"di|", "to \"disk/|", NULL);
    check_tab("to disk/\"x\"|", "to \"disk/x y/|", NULL);
    check_tab("to o|", "to \"one file\" |", NULL);
    check_tab("to o| x", "to \"one file\" | x", NULL); /* in the middle */
    check_tab("to o|x", "to \"one file\" |x", NULL);
    check_tab("to \"one f|", "to \"one file\" |", NULL);
    check_tab("to \"one file\"|", "to \"one file\" |", NULL);
    check_tab("to one f|", "to one f|", NULL); /* two words */
    check_tab("to m|", "to \"my |", NULL);    /* the common part ends in a space */
    check_tab("to \"my |", "to \"my |", "my a  my b  \n");
    check_tab("to \"my\"|", "to \"my |", NULL);
    check_tab("to \"my a|", "to \"my a\" |", NULL);
    check_tab("to s|", "to \"say \\\"hi\\\"\" |", NULL);
    check_tab("to \"say \\\"|", "to \"say \\\"hi\\\"\" |", NULL);
    check_tab("to e|", "to end\\ |", NULL);
    check_tab("to a|", "to \"an end\"\\ |", NULL); /* or the \ would keep the quote open */
    check_tab("to \"q|", "to \"q|", NULL);

    /* The quotes don't fit, or just. */
    memset(long_line, ' ', LINE_BYTES);
    memcpy(long_line + LINE_BYTES - 12, "to o|", 6);
    memcpy(wanted, long_line, sizeof wanted);
    strcpy(wanted + LINE_BYTES - 12, "to o|");
    check_tab(long_line, wanted, NULL);
    memmove(long_line, long_line + 2, LINE_BYTES);
    memcpy(wanted, long_line, sizeof wanted);
    strcpy(strchr(wanted, 'o') - 1, "to \"one file\" |");
    CHECK(strlen(wanted) == LINE_BYTES + 1);
    check_tab(long_line, wanted, NULL);
    check_tab("to L|", "to L|", NULL);
}

void kernel_main(void)
{
    test_words();
    test_run();
    test_tab();
    test_tab_quotes();
    test_end();
}
