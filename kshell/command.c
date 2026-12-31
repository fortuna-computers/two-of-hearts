/* From the line that was typed to the command that runs. */
#include <string.h>

#include "internal.h"
#include "part.h"

/* ---- Words ---- */

bool split_words(char *text, char *words[MAX_WORDS], unsigned *count)
{
    const char *from = text;
    char *to = text; /* never after from */
    bool quoted = false;

    *count = 0;
    for (;;) {
        from += strspn(from, " ");
        if (*from == '\0')
            return true;
        words[(*count)++] = to;
        for (; *from && (quoted || *from != ' '); from++) {
            if (quoted && from[0] == '\\' && from[1] == '"')
                *to++ = *++from;
            else if (*from == '"')
                quoted = !quoted;
            else
                *to++ = *from;
        }
        if (quoted)
            return false;
        if (*from == ' ') /* before the zero, which may take its place */
            from++;
        bool last = *from == '\0';
        *to++ = '\0';
        if (last)
            return true;
    }
}

/* ---- Finding ---- */

/* Command number n of all the tables, or NULL. */
static const KshellCommand *command_number(CommandTables tables, unsigned n)
{
    for (; *tables; tables++)
        for (const KshellCommand *c = *tables; c->name; c++)
            if (n-- == 0)
                return c;
    return NULL;
}

static const KshellCommand *find_command(CommandTables tables, const char *name)
{
    const KshellCommand *command;

    for (unsigned n = 0; (command = command_number(tables, n)) != NULL; n++)
        if (strcmp(command->name, name) == 0)
            return command;
    return NULL;
}

/* ---- Running ---- */

/* Counts the words of "ADDRESS [BYTES]". */
static bool right_count(const char *arguments, unsigned count)
{
    unsigned least = 0, most = 0;

    while (*arguments) {
        size_t length = strcspn(arguments, " ");

        most++;
        if (arguments[0] != '[')
            least++;
        const char *many = strstr(arguments, "...");
        if (many && many < arguments + length)
            most = MAX_WORDS;
        arguments += length;
        arguments += strspn(arguments, " ");
    }
    return count >= least && count <= most;
}

static void print_usage(KshellColor color, const KshellCommand *command)
{
    kshell_print(color, "usage: %s%s%s\n", command->name, *command->arguments ? " " : "",
                 command->arguments);
}

/* The words of a line, for the command that runs or for Tab: Tab only works at the prompt, when no
 * command runs. */
static struct {
    char text[LINE_BYTES + 2]; /* Tab may add a quote */
    char *words[MAX_WORDS + 1]; /* and an empty word */
    unsigned count;
} parsed;

void command_run(CommandTables tables, const char *line)
{
    char **words = parsed.words;

    strcpy(parsed.text, line);
    if (!split_words(parsed.text, words, &parsed.count)) {
        kshell_print(COLOR_ERROR, "a \" is missing at the end\n");
        return;
    }
    unsigned count = parsed.count;
    if (count == 0)
        return;
    const KshellCommand *command = find_command(tables, words[0]);
    if (!command)
        kshell_print(COLOR_ERROR, "%s: no such command; help lists them\n", words[0]);
    else if (!right_count(command->arguments, count - 1))
        print_usage(COLOR_ERROR, command);
    else if (part_after_crash() && !command->after_crash)
        kshell_print(COLOR_ERROR, "%s: not after a crash\n", command->name);
    else
        command->run(count - 1, words + 1);
}

/* ---- Tab ---- */

/* The word that ends at the cursor. It and those before it are in `parsed`. */
static struct {
    CommandTables tables;
    size_t start; /* of the word, in the line */
    bool quotes;  /* it has some */
} tab;

/* Finds where the word starts, as split_words does. True if its quotes are still open. */
static bool find_start(const KshellLine *line)
{
    bool quoted = false;

    tab.start = 0;
    tab.quotes = false;
    for (size_t i = 0; i < line->cursor; i++) {
        if (line->text[i] == '"') {
            tab.quotes = true;
            if (!quoted || line->text[i - 1] != '\\')
                quoted = !quoted;
        } else if (line->text[i] == ' ' && !quoted) {
            tab.start = i + 1;
            tab.quotes = false;
        }
    }
    return quoted;
}

/* False if it can't be completed. */
static bool read_tab(CommandTables tables, const KshellLine *line)
{
    size_t size = line->cursor;

    tab.tables = tables;
    memcpy(parsed.text, line->text, size);
    if (find_start(line))
        parsed.text[size++] = '"';
    parsed.text[size] = '\0';
    if (!split_words(parsed.text, parsed.words, &parsed.count)) /* a "\" just before the cursor */
        return false;
    if (tab.start == line->cursor)
        parsed.words[parsed.count++] = parsed.text + sizeof parsed.text - 1; /* always zero */
    return true;
}

/* The next candidate that begins as the word. *n begins at 0. */
static const char *next_candidate(unsigned *n)
{
    const char *word = parsed.words[parsed.count - 1], *candidate;
    const KshellCommand *command = NULL;

    if (parsed.count > 1) {
        command = find_command(tab.tables, parsed.words[0]);
        if (!command || !command->complete)
            return NULL;
    }
    for (;;) {
        if (command) {
            candidate = command->complete(parsed.count - 1, parsed.words + 1, (*n)++);
        } else {
            const KshellCommand *named = command_number(tab.tables, (*n)++);
            candidate = named ? named->name : NULL;
        }
        if (!candidate || strncmp(candidate, word, strlen(word)) == 0)
            return candidate;
    }
}

/* As it is typed, between quotes if it needs them or had them. Only a complete word gets the last
 * quote, and a space. Returns the size. */
static size_t write_word(const char *word, bool complete, char to[2 * LINE_BYTES + 5])
{
    bool quotes = tab.quotes || strpbrk(word, " \"");
    size_t length = strlen(word), inside = length, size = 0;

    /* A "\" at the end goes after the last quote, or it would take its meaning away. */
    while (quotes && complete && inside > 0 && word[inside - 1] == '\\')
        inside--;
    if (quotes)
        to[size++] = '"';
    for (size_t i = 0; i < inside; i++) {
        if (word[i] == '"')
            to[size++] = '\\';
        to[size++] = word[i];
    }
    if (quotes && complete)
        to[size++] = '"';
    memcpy(to + size, word + inside, length - inside);
    size += length - inside;
    if (complete)
        to[size++] = ' ';
    return size;
}

TabResult command_complete(CommandTables tables, KshellLine *line)
{
    /* A longer candidate is cut, and then doesn't fit in the line, which has a command too. */
    static char written[2 * LINE_BYTES + 5];
    static char common[LINE_BYTES + 2];
    unsigned n = 0, found = 0;
    const char *candidate;

    if (!read_tab(tables, line))
        return TAB_NOTHING;
    size_t typed = strlen(parsed.words[parsed.count - 1]);
    while ((candidate = next_candidate(&n)) != NULL) {
        size_t same = 0;

        if (found++ == 0) {
            strncpy(common, candidate, LINE_BYTES);
            continue;
        }
        while (common[same] && common[same] == candidate[same])
            same++;
        common[same] = '\0';
    }
    if (found == 0)
        return TAB_NOTHING;
    char last = common[0] ? common[strlen(common) - 1] : '\0';
    bool complete = found == 1 && last != '.' && last != '/';
    if (!complete && strlen(common) == typed)
        return TAB_SEVERAL;
    size_t size = write_word(common, complete, written);
    return line_replace(line, tab.start, written, size) ? TAB_CHANGED : TAB_NOTHING;
}

void command_list(CommandTables tables, const KshellLine *line)
{
    unsigned n = 0;
    const char *candidate;

    if (!read_tab(tables, line))
        return;
    while ((candidate = next_candidate(&n)) != NULL)
        kshell_print(COLOR_NORMAL, "%s  ", candidate);
    kshell_print(COLOR_NORMAL, "\n");
}

/* ---- help ---- */

#define HELP_COLUMN 27

static void run_help(unsigned count, char **words)
{
    const KshellCommand *command;

    if (count == 1) {
        command = find_command(kshell_commands, words[0]);
        if (command) {
            print_usage(COLOR_NORMAL, command);
            kshell_print(COLOR_NORMAL, "%s\n", command->help);
        } else {
            kshell_print(COLOR_ERROR, "%s: no such command; help lists them\n", words[0]);
        }
        return;
    }
    for (unsigned n = 0; (command = command_number(kshell_commands, n)) != NULL; n++) {
        int used = (int)(strlen(command->name) + strlen(command->arguments)) + 1;

        kshell_print(COLOR_NAME, "%s", command->name);
        kshell_print(COLOR_NORMAL, " %s%*s  %s\n", command->arguments,
                     used < HELP_COLUMN ? HELP_COLUMN - used : 0, "", command->help);
    }
}

static const char *complete_help(unsigned count, char **words, unsigned n)
{
    const KshellCommand *command = command_number(kshell_commands, n);

    (void)words;
    return count == 1 && command ? command->name : NULL;
}

static const KshellCommand help_commands[] = {
    { "help", "[NAME]", "lists the commands, or explains one", true, run_help, complete_help },
    { 0 },
};

const KshellCommand *const kshell_commands[] = {
    help_commands, check_commands, parts_commands, folders_commands, contents_commands,
    edit_commands, copy_commands, change_commands, system_commands, programs_commands,
    network_commands, bluetooth_commands, format_commands, basic_commands, NULL
};
