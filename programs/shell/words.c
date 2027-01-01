/* A line into commands, without the system: it is tested alone, on the PC (test/pc/shell-words.c). See shell.h. */
#include "shell.h"

#include <stdlib.h>
#include <string.h>

typedef enum { PART_END, PART_WORD, PART_PIPE, PART_INPUT, PART_OUTPUT, PART_OUTPUT_AT_END, PART_ERROR, PART_BACKGROUND } Part;

typedef struct {
    const char *at;
    char *text; /* where the next word goes, and its marks */
    bool *wild;
    Word word; /* the last one that was read */
    const char *wrong;
} Reader;

/* Reads a word: *at is on its first character. */
static Part read_word(Reader *r)
{
    char quote = '\0';
    bool any_wild = false;

    r->word = (Word){ .text = r->text };

    const bool *marks = r->wild;

    for (; *r->at && (quote || !strchr(" \t|<>&", *r->at)); r->at++) {
        if (quote == '"' && r->at[0] == '\\' && r->at[1] == '"') {
            r->at++;
        } else if (*r->at == quote) {
            quote = '\0';
            continue;
        } else if (!quote && (*r->at == '"' || *r->at == '\'')) {
            quote = *r->at;
            continue;
        }
        *r->wild = !quote && (*r->at == '*' || *r->at == '?');
        any_wild = any_wild || *r->wild;
        r->wild++;
        *r->text++ = *r->at;
    }
    *r->text++ = '\0';
    r->wild++;
    if (any_wild)
        r->word.wild = marks;
    if (quote)
        r->wrong = "a quote isn't closed";
    return PART_WORD;
}

static Part read_part(Reader *r)
{
    static const struct {
        const char *text;
        Part part;
    } signs[] = { /* ">>" before ">" */
        { "|", PART_PIPE }, { "<", PART_INPUT }, { ">>", PART_OUTPUT_AT_END }, { ">", PART_OUTPUT },
        { "2>", PART_ERROR }, { "&", PART_BACKGROUND },
    };

    r->at += strspn(r->at, " \t");
    if (*r->at == '\0')
        return PART_END;
    for (size_t i = 0; i < sizeof signs / sizeof *signs; i++) {
        size_t size = strlen(signs[i].text);

        if (strncmp(r->at, signs[i].text, size) == 0) {
            r->at += size;
            return signs[i].part;
        }
    }
    return read_word(r);
}

/* The file after <, >, >> or 2>. */
static const char *read_file_name(Reader *r, Part part, Command *command)
{
    Word *file = part == PART_INPUT ? &command->input : part == PART_ERROR ? &command->error : &command->output;

    if (file->text)
        return part == PART_INPUT ? "two inputs for one command" :
               part == PART_ERROR ? "two 2> for one command" : "two outputs for one command";
    if (read_part(r) != PART_WORD)
        return part == PART_INPUT ? "no file name after <" : part == PART_ERROR ? "no file name after 2>" :
               part == PART_OUTPUT ? "no file name after >" : "no file name after >>";
    *file = r->word;
    if (part == PART_OUTPUT_AT_END)
        command->output_at_end = true;
    return r->wrong;
}

/* What can only be seen when a command is whole. */
static const char *check_command(const Line *line, int number)
{
    const Command *command = &line->commands[number];
    bool from_pipe = number > 0, to_pipe = number < line->count - 1;

    if (command->count == 0)
        return from_pipe || to_pipe ? "no command beside a |" : "no command";
    if (from_pipe && command->input.text)
        return "a command after | has its input from it, not from a file";
    if (to_pipe && command->output.text)
        return "a command before | gives its output to it, not to a file";
    return NULL;
}

static const char *read_commands(Reader *r, Line *line, Word *words)
{
    Command *command = &line->commands[0];
    const char *wrong = NULL;
    Part part;

    line->count = 1;
    command->words = words;
    while (!wrong && (part = read_part(r)) != PART_END) {
        switch (part) {
        case PART_WORD:
            *words++ = r->word;
            command->count++;
            wrong = r->wrong;
            break;
        case PART_PIPE:
            if (line->count == COMMANDS_MOST)
                return "more than 16 commands";
            command = &line->commands[line->count++];
            command->words = words;
            break;
        case PART_BACKGROUND:
            if (read_part(r) != PART_END)
                return "& goes only at the end of the line";
            line->background = true;
            break;
        default:
            wrong = read_file_name(r, part, command);
        }
    }
    for (int i = 0; !wrong && i < line->count; i++)
        wrong = check_command(line, i);
    return wrong;
}

const char *line_read(const char *text, Line *line)
{
    size_t size = strlen(text);

    *line = (Line){ 0 };
    if (text[strspn(text, " \t")] == '\0')
        return NULL;

    /* A word takes at least one character of the line, and here one more, for its end. */
    Word *words = malloc(size * sizeof *words + 2 * size + 2 * size * sizeof(bool));

    if (!words)
        return "not enough memory";

    Reader reader = { .at = text, .text = (char *)(words + size), .wild = (bool *)((char *)(words + size) + 2 * size) };
    const char *wrong = read_commands(&reader, line, words);

    line->memory = words;
    if (wrong)
        line_free(line);
    return wrong;
}

void line_free(Line *line)
{
    free(line->memory);
    *line = (Line){ 0 };
}

/* ---- Wildcards ---- */

/* The first byte after one character of UTF-8. */
static const char *next_character(const char *at)
{
    at++;
    while (((unsigned char)*at & 0xC0) == 0x80)
        at++;
    return at;
}

bool name_fits(const char *name, const char *pattern, const bool *wild, size_t size)
{
    size_t i = 0, star = size; /* the place of the last "*"; size: none yet */
    const char *star_name = NULL; /* where what it takes ends */

    if (name[0] == '.' && (size == 0 || wild[0]))
        return false;
    while (*name || i < size) {
        if (i < size && wild[i] && pattern[i] == '*') {
            star = i++;
            star_name = name;
        } else if (i < size && *name && wild[i]) {
            i++;
            name = next_character(name);
        } else if (i < size && *name == pattern[i]) { /* pattern has no zeros */
            i++;
            name++;
        } else if (star < size && *star_name) { /* the star takes one more */
            star_name = next_character(star_name);
            name = star_name;
            i = star + 1;
        } else {
            return false;
        }
    }
    return true;
}
