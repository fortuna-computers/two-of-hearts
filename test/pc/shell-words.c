/* The part of the program `shell` that needs no system, programs/shell/words.c, alone: with the PC's own C library, GCC's
 * checks of memory, and no kernel. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../programs/shell/shell.h"

static int failures;

static void check(bool good, int line, const char *what)
{
    if (good)
        return;
    failures++;
    printf("shell-words.c:%d: %s\n", line, what);
}
#define CHECK(condition) check((condition), __LINE__, #condition)

enum { RANDOM_LINES = 200000, RANDOM_MOST = 40 };

/* ---- Lines ---- */

static void add(char *to, const char *text)
{
    strcat(to, text);
}

static void add_word(char *to, const Word *word)
{
    add(to, "[");
    for (size_t i = 0; word->text[i]; i++) {
        if (word->wild && word->wild[i])
            add(to, "~"); /* marks a wildcard */
        strncat(to, &word->text[i], 1);
    }
    add(to, "]");
}

/* A line in one text, such as "[a][b] >[file] | [c] &". */
static void describe(const Line *line, char *to)
{
    *to = '\0';
    for (int i = 0; i < line->count; i++) {
        const Command *c = &line->commands[i];

        add(to, i > 0 ? " | " : "");
        for (int k = 0; k < c->count; k++)
            add_word(to, &c->words[k]);
        if (c->input.text)
            add(to, " <"), add_word(to, &c->input);
        if (c->output.text)
            add(to, c->output_at_end ? " >>" : " >"), add_word(to, &c->output);
        if (c->error.text)
            add(to, " 2>"), add_word(to, &c->error);
    }
    add(to, line->background ? " &" : "");
}

/* wanted: as in describe, or what is wrong with it. */
static void check_line(const char *text, const char *wanted)
{
    char found[1000];
    Line line;
    const char *wrong = line_read(text, &line);

    if (wrong)
        strcpy(found, wrong);
    else
        describe(&line, found);
    CHECK(strcmp(found, wanted) == 0);
    if (strcmp(found, wanted) != 0)
        printf("%s: \"%s\", not \"%s\"\n", text, found, wanted);
    if (!wrong)
        line_free(&line);
}

static void test_words(void)
{
    check_line("", "");
    check_line(" \t ", "");
    check_line("ls", "[ls]");
    check_line("  ls \t-l  /sd ", "[ls][-l][/sd]");
    check_line("a \"b c\" 'd e'", "[a][b c][d e]");
    check_line("a b\"c d\"e'f g'h", "[a][bc def gh]");
    check_line("a \"\" ''", "[a][][]");
    check_line("\"\"", "[]");
    check_line("a \"b\\\"c\" \"\\\"\"", "[a][b\"c][\"]");
    check_line("a 'b\\' c", "[a][b\\][c]");     /* only in double quotes */
    check_line("a b\\\"c d\"", "[a][b\\c d]");  /* outside of them it is an ordinary character */
    check_line("a \\n \"\\n\" \"\\\\b\"", "[a][\\n][\\n][\\\\b]");
    check_line("a \"it's\" 'say \"b\"'", "[a][it's][say \"b\"]");
    check_line("a \"| < > & 2> *\"", "[a][| < > & 2> *]");
    check_line("écho ♥", "[écho][♥]");
}

static void test_signs(void)
{
    check_line("a|b", "[a] | [b]");
    check_line("a x | b y | c", "[a][x] | [b][y] | [c]");
    check_line("a<f", "[a] <[f]");
    check_line("a >f b", "[a][b] >[f]");
    check_line("> f a b", "[a][b] >[f]");
    check_line("a>>f", "[a] >>[f]");
    check_line("a 2>f", "[a] 2>[f]");
    check_line("2>f a", "[a] 2>[f]");
    check_line("a2>b", "[a2] >[b]");
    check_line("a 2 > b", "[a][2] >[b]");
    check_line("a \"2\">b", "[a][2] >[b]");
    check_line("a 22>b", "[a][22] >[b]");
    check_line("a <i >o 2>e", "[a] <[i] >[o] 2>[e]");
    check_line("a <i 2>e | b 2>\"e 2\" >>o", "[a] <[i] 2>[e] | [b] >>[o] 2>[e 2]");
    check_line("a&", "[a] &");
    check_line("a b | c & ", "[a][b] | [c] &");
    check_line("a >\"\"", "[a] >[]");
}

static void test_wild(void)
{
    check_line("a *.mp3 b?", "[a][~*.mp3][b~?]");
    check_line("a \"*\"* '?'", "[a][*~*][?]");
    check_line("a >*", "[a] >[~*]");
}

static void test_wrong(void)
{
    const char *beside = "no command beside a |", *background = "& goes only at the end of the line";
    const char *from = "a command after | has its input from it, not from a file";
    const char *to = "a command before | gives its output to it, not to a file";
    char many[100] = "a";

    check_line("a \"b", "a quote isn't closed");
    check_line("a 'b\"", "a quote isn't closed");
    check_line("a >\"b", "a quote isn't closed");
    check_line("a \"b\\\"", "a quote isn't closed");
    check_line("a <", "no file name after <");
    check_line("a > | b", "no file name after >");
    check_line("a >> &", "no file name after >>");
    check_line("a 2>", "no file name after 2>");
    check_line("a >>>b", "no file name after >>");
    check_line("a <b <c", "two inputs for one command");
    check_line("a >b >>c", "two outputs for one command");
    check_line("a 2>b 2>c", "two 2> for one command");
    check_line("|", beside);
    check_line("a |", beside);
    check_line("| a", beside);
    check_line("a || b", beside);
    check_line("a | >b", beside);
    check_line("a | &", beside);
    check_line("&", "no command");
    check_line(">a", "no command");
    check_line("a | b <c", from);
    check_line("a >c | b", to);
    check_line("a >>c | b", to);
    check_line("a & b", background);
    check_line("a && b", background);
    check_line("a & | b", background);
    for (int i = 1; i < COMMANDS_MOST; i++)
        add(many, "|a");
    check_line(many, "[a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a] | [a]");
    add(many, "|a");
    check_line(many, "more than 16 commands");
}

/* Each is in memory of its own size, so that the checks of memory see a step outside. */
static void test_random(void)
{
    static const char letters[] = "ab2 \t\"'\\|<>&*?/.\xC3\xA9";
    unsigned right = 0;

    srand(1);
    for (int i = 0; i < RANDOM_LINES; i++) {
        size_t size = (size_t)rand() % RANDOM_MOST;
        char *text = malloc(size + 1), found[1000];
        Line line;

        for (size_t k = 0; k < size; k++)
            text[k] = letters[(size_t)rand() % (sizeof letters - 1)];
        text[size] = '\0';
        if (!line_read(text, &line)) {
            describe(&line, found);
            line_free(&line);
            right++;
        } else {
            CHECK(line.count == 0 && line.memory == NULL);
        }
        free(text);
    }
    CHECK(right > RANDOM_LINES / 100);
}

/* ---- Names ---- */

static void check_fits(const char *pattern, const char *name, bool wanted)
{
    Line line;
    char text[100] = "a ";
    bool wild[50] = { false };

    CHECK(line_read(strcat(text, pattern), &line) == NULL);

    const Word *word = &line.commands[0].words[1];
    size_t size = strlen(word->text);

    if (word->wild)
        memcpy(wild, word->wild, size);

    bool fits = name_fits(name, word->text, wild, size);

    CHECK(fits == wanted);
    if (fits != wanted)
        printf("%s and %s\n", pattern, name);
    line_free(&line);
}

static void test_names(void)
{
    check_fits("*", "song.mp3", true);
    check_fits("*.mp3", "song.mp3", true);
    check_fits("*.mp3", "song.mp3.txt", false);
    check_fits("*.mp3", "a.mp3.mp3", true);
    check_fits("s*g*3", "song.mp3", true);
    check_fits("s*x*3", "song.mp3", false);
    check_fits("song.mp3*", "song.mp3", true);
    check_fits("*a*b*a*", "xxabbxa", true);
    check_fits("*aab", "aaaab", true);
    check_fits("**", "a", true);
    check_fits("?", "a", true);
    check_fits("?", "ab", false);
    check_fits("?\?", "a", false);
    check_fits("?*", "a", true);
    check_fits("a?", "a", false);
    check_fits("?", "é", true);
    check_fits("?\?", "é", false);
    check_fits("?.txt", "♥.txt", true);
    check_fits("*?", "é", true);
    check_fits("*é", "éé", true);
    check_fits("S*", "song", false);
    check_fits("*", ".hidden", false);
    check_fits("?hidden", ".hidden", false);
    check_fits(".*", ".hidden", true);
    check_fits("\".\"*", ".hidden", true);
    check_fits(".*", "shown", false);
    check_fits("\"*\"*", "*a", true);
    check_fits("\"*\"*", "ba", false);
}

int main(void)
{
    test_words();
    test_signs();
    test_wild();
    test_wrong();
    test_random();
    test_names();
    printf("RESULT: %s\n", failures ? "failed" : "ok");
    return failures != 0;
}
