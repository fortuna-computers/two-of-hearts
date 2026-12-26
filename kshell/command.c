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

void command_run(CommandTables tables, const char *line)
{
    static char text[LINE_BYTES + 1];
    static char *words[MAX_WORDS];
    unsigned count;

    strcpy(text, line);
    if (!split_words(text, words, &count)) {
        kshell_print(COLOR_ERROR, "a \" is missing at the end\n");
        return;
    }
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

/* The word that ends at the cursor, and those before it. */
typedef struct {
    CommandTables tables;
    char text[LINE_BYTES + 2];
    char *words[MAX_WORDS + 1];
    unsigned count; /* at least 1: the last one may be empty */
} Tab;

static Tab tab;

/* False if it can't be completed: names never need quotes. */
static bool read_tab(CommandTables tables, const KshellLine *line)
{
    tab.tables = tables;
    memcpy(tab.text, line->text, line->cursor);
    tab.text[line->cursor] = '\0';
    char *space = strrchr(tab.text, ' ');
    if (strchr(space ? space : tab.text, '"'))
        return false;
    if (!split_words(tab.text, tab.words, &tab.count))
        return false;
    if (line->cursor == 0 || line->text[line->cursor - 1] == ' ')
        tab.words[tab.count++] = tab.text + sizeof tab.text - 1; /* always zero */
    return true;
}

/* The next candidate that begins as the word. *n begins at 0. */
static const char *next_candidate(unsigned *n)
{
    const char *word = tab.words[tab.count - 1], *candidate;
    const KshellCommand *command = NULL;

    if (tab.count > 1) {
        command = find_command(tab.tables, tab.words[0]);
        if (!command || !command->complete)
            return NULL;
    }
    for (;;) {
        if (command) {
            candidate = command->complete(tab.count - 1, tab.words + 1, (*n)++);
        } else {
            const KshellCommand *named = command_number(tab.tables, (*n)++);
            candidate = named ? named->name : NULL;
        }
        if (!candidate || strncmp(candidate, word, strlen(word)) == 0)
            return candidate;
    }
}

bool command_complete(CommandTables tables, KshellLine *line)
{
    static char common[LINE_BYTES + 2];
    unsigned n = 0, found = 0;
    const char *candidate;

    if (!read_tab(tables, line))
        return false;
    size_t typed = strlen(tab.words[tab.count - 1]);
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
        return false;
    if (found == 1 && common[strlen(common) - 1] != '.')
        strcat(common, " ");
    size_t more = strlen(common) - typed;
    if (more == 0)
        return true;
    line_insert(line, common + typed, more);
    return false;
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

#define HELP_COLUMN 26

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

        kshell_print(COLOR_TITLE, "%s", command->name);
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
    help_commands, check_commands, parts_commands, system_commands, basic_commands, NULL
};
