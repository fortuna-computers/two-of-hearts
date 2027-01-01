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
        LineEnd end;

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
        if (line_read_end(text, &end)) {
            CHECK(end.start <= size && strlen(end.word.text) <= size - end.start);
            line_end_free(&end);
        }
        free(text);
    }
    CHECK(right > RANDOM_LINES / 100);
}

/* ---- Tab ---- */

/* The word at the end: where it starts, what it is, and as what, such as "3 [b c] quotes argument 1 of a". */
static void check_end(const char *text, const char *wanted)
{
    char found[200] = "nothing";
    LineEnd end;

    if (line_read_end(text, &end)) {
        int size = snprintf(found, sizeof found, "%zu [%s]%s%s", end.start, end.word.text, end.word.wild ? " wild" : "",
                            end.quotes ? " quotes" : "");

        if (end.is_file)
            snprintf(found + size, sizeof found - (size_t)size, " file");
        else if (end.position == 0)
            snprintf(found + size, sizeof found - (size_t)size, " command");
        else
            snprintf(found + size, sizeof found - (size_t)size, " argument %d of %s, after %s", end.position, end.name,
                     end.position > 1 ? end.first : "none");
        line_end_free(&end);
    }
    CHECK(strcmp(found, wanted) == 0);
    if (strcmp(found, wanted) != 0)
        printf("%s: \"%s\", not \"%s\"\n", text, found, wanted);
}

static void test_end_of_line(void)
{
    check_end("", "0 [] command");
    check_end("  ", "2 [] command");
    check_end("pl", "0 [pl] command");
    check_end("  pl", "2 [pl] command");
    check_end("a ", "2 [] argument 1 of a, after none");
    check_end("a b", "2 [b] argument 1 of a, after none");
    check_end("a \"b c", "2 [b c] quotes argument 1 of a, after none");
    check_end("a 'b c", "2 [b c] quotes argument 1 of a, after none");
    check_end("a \"b c\"", "2 [b c] quotes argument 1 of a, after none");
    check_end("a \"b c\" ", "8 [] argument 2 of a, after b c");
    check_end("a b c d", "6 [d] argument 3 of a, after b");
    check_end("a b|c", "4 [c] command");
    check_end("a b| ", "5 [] command");
    check_end("a b|c d", "6 [d] argument 1 of c, after none");
    check_end("a <b", "3 [b] file");
    check_end("a >", "3 [] file");
    check_end("a >> b", "5 [b] file");
    check_end("a 2>b", "4 [b] file");
    check_end("a > b c", "6 [c] argument 1 of a, after none");
    check_end("> b c", "4 [c] command");
    check_end("a > | b", "6 [b] command");
    check_end("a *.m", "2 [*.m] wild argument 1 of a, after none");
    check_end("a \"*\"", "2 [*] quotes argument 1 of a, after none");
    check_end("a & b", "nothing");
    check_end("a &", "nothing");
}

static void check_write(const char *word, bool quotes, bool is_whole, const char *wanted)
{
    char written[100];
    size_t size = word_write(word, quotes, is_whole, written);

    CHECK(size == strlen(wanted) && memcmp(written, wanted, size) == 0);
}

/* A word at random, written, is read again as it was. */
static void test_write(void)
{
    static const char letters[] = "ab2 \t\"'\\|<>&*?/.\xC3\xA9";

    check_write("song", false, true, "song ");
    check_write("so", false, false, "so");
    check_write("so", true, false, "\"so");
    check_write("two words", false, true, "\"two words\" ");
    check_write("two words/", false, false, "\"two words/");
    check_write("a&b", false, true, "\"a&b\" ");
    check_write("it's", false, true, "\"it's\" ");
    check_write("a\"b", false, true, "\"a\\\"b\" ");
    check_write("a b\\", false, true, "\"a b\"\\ ");
    for (int i = 0; i < RANDOM_LINES / 4; i++) {
        size_t size = 1 + (size_t)rand() % 10;
        char word[11] = "", *text = malloc(2 * size + WORD_MORE + 1);
        Line line;

        for (size_t k = 0; k < size; k++)
            word[k] = letters[(size_t)rand() % (sizeof letters - 1)];
        text[word_write(word, rand() % 2, true, text)] = '\0';
        CHECK(!line_read(text, &line) && line.count == 1 && line.commands[0].count == 1 &&
              strcmp(line.commands[0].words[0].text, word) == 0 && !line.commands[0].words[0].wild);
        line_free(&line);
        free(text);
    }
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
    test_end_of_line();
    test_write();
    test_names();
    printf("RESULT: %s\n", failures ? "failed" : "ok");
    return failures != 0;
}
