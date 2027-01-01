/* edit: kshell's editor on a file, or on a database as TOML. What it does: doc/user/shell.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "base2h/base2h.h"
#include "kshell/editor.h"
#include "res2h/res2h.h"
#include "shell.h"
#include "utilities/utf8.h"

typedef struct {
    const char *word; /* the path, as it was typed */
    char path[PATH_SIZE];
    Block *block; /* open from the start to the end, so that a save of a database changes only what was edited. NULL: a
                   * new file, not saved yet */
    bool is_new;
    bool is_database; /* one that isn't a file */
    bool read_only;
    char *text; /* until the editor takes it */
    size_t size;
    Editor editor;
    bool failed;  /* the last save did */
    int bad_line; /* that isn't valid TOML or JSON, or 0; also after a save that worked */
} Editing;

static Editing editing;

/* ---- Opening ---- */

static const char *name_of(const char *path)
{
    return strrchr(path, '/') + 1;
}

/* The folder where a new file would be. */
static bool has_folder(const char *path)
{
    char folder[PATH_SIZE];
    size_t size = (size_t)(name_of(path) - path);

    if (size > 1) /* but for "/" */
        size--;
    memcpy(folder, path, size);
    folder[size] = '\0';
    return path_is_folder(folder);
}

static Error open_block(Editing *s)
{
    Error e = res2h_block_open(s->path, OPEN_WRITE, &s->block);

    if (e != ERROR_FILE_READ_ONLY)
        return e;
    s->read_only = true;
    return res2h_block_open(s->path, OPEN_READ, &s->block);
}

static bool is_text(const char *text, size_t size)
{
    uint32_t character;

    for (size_t at = 0; at < size;) {
        at += utf8_decode(text + at, size - at, &character);
        if (!character_is_text(character))
            return false;
    }
    return true;
}

static Error read_text(Editing *s, size_t size)
{
    size_t got;
    Error e = OK;

    s->text = malloc(size > 0 ? size : 1);
    if (!s->text)
        return ERROR_NO_MEMORY;
    while (s->size < size) {
        e = res2h_block_read(s->block, s->size, s->text + s->size, size - s->size, &got);
        if (e != OK || got == 0)
            break;
        s->size += got;
    }
    return e;
}

/* NULL, or why what is open can't be edited. */
static const char *load(Editing *s)
{
    Res2hInfo info = { 0 };
    uint64_t size = 0;
    Error e = res2h_info(HANDLE(s->block), &info);

    s->is_database = info.type == RES2H_DATABASE;
    if (e == OK)
        e = res2h_block_size(s->block, &size);
    if (e == OK && size > EDITOR_LONGEST)
        return "over 1 MB, too long for edit";
    if (e == OK)
        e = read_text(s, (size_t)size);
    if (e != OK)
        return res2h_error_text(e);
    return is_text(s->text, s->size) ? NULL : "not text";
}

/* NULL, or why not. */
static const char *open_path(Editing *s)
{
    static const char other[] = "edit is for files and databases";
    B2hFileInfo info;

    if (path_is_folder(s->path))
        return "a folder";
    /* A device's block is no text, and writing in it could ruin it. */
    if (b2h_file_info(s->path, &info) == OK && info.type == B2H_BLOCK)
        return other;

    Error e = open_block(s);

    if (e == OK)
        return load(s);
    if (e == ERROR_WRONG_TYPE) /* a stream */
        return other;
    if (e == ERROR_FILE_NOT_FOUND && has_folder(s->path)) {
        s->is_new = true;
        return NULL;
    }
    return path_is_database(s->path) ? "a database: use dbset" : res2h_error_text(e);
}

/* ---- Saving ---- */

static bool has_ending(const char *path, const char *ending)
{
    size_t size = strlen(path), length = strlen(ending);

    return size > length && strcasecmp(path + size - length, ending) == 0;
}

static bool is_json(const Editing *s)
{
    return !s->is_database && has_ending(s->path, ".json");
}

static Error write_text(Editing *s)
{
    const Editor *editor = &s->editor;
    uint64_t size;
    Error e = res2h_block_size(s->block, &size);

    /* Before the text: if it doesn't fit, the old one is still whole. */
    if (e == OK && size != editor->size)
        e = res2h_block_resize(s->block, editor->size);
    if (e == OK && editor->size > 0)
        e = res2h_block_write(s->block, 0, editor->text, editor->size, NULL);
    return e == OK ? res2h_flush(HANDLE(s->block), &s->bad_line) : e;
}

/* A file that nobody has open as a database takes any text. To read it as one, it can't be open to write. */
static Error find_mistake(Editing *s)
{
    Database *db;

    if (s->is_database || (!is_json(s) && !has_ending(s->path, ".toml")))
        return OK;

    Error e = res2h_block_close(s->block);

    s->block = NULL;
    if (e != OK)
        return e;
    if (res2h_db_open(s->path, OPEN_READ, &db, &s->bad_line, 0) == OK)
        res2h_db_close(db);
    res2h_block_open(s->path, OPEN_WRITE, &s->block); /* if not, the next save says why */
    return OK;
}

static Error save(Editing *s)
{
    Error e = OK;

    s->bad_line = 0;
    if (!s->block)
        e = res2h_block_open(s->path, OPEN_WRITE | (s->is_new ? OPEN_NEW : 0), &s->block);
    if (e != OK)
        return e;
    s->is_new = false;
    e = write_text(s);
    return e == OK ? find_mistake(s) : e;
}

static void save_text(Editing *s)
{
    Editor *editor = &s->editor;
    Error e = save(s);

    s->failed = e != OK;
    if (e == OK)
        editor->changed = false;
    if (s->bad_line > 0) {
        snprintf(editor->message, sizeof editor->message, "%s line %d isn't valid %s",
                 e == OK ? "saved, but" : "not saved:", s->bad_line, is_json(s) ? "JSON" : "TOML");
        editor_go_to_line(editor, (unsigned)s->bad_line);
    } else if (e == OK) {
        char size[32];

        size_to_text(editor->size, size);
        snprintf(editor->message, sizeof editor->message, "saved, %s byte%s", size, editor->size == 1 ? "" : "s");
    } else {
        snprintf(editor->message, sizeof editor->message, "not saved: %s", res2h_error_text(e));
    }
}

/* Closing a database saves what was written. What it refused isn't to be tried again, so it gets a text that is never
 * valid. */
static Error close_block(Editing *s)
{
    if (!s->block)
        return OK;
    if (s->failed && s->is_database) {
        res2h_block_resize(s->block, 1);
        res2h_block_write(s->block, 0, "=", 1, NULL);
    }

    Error e = res2h_block_close(s->block);

    return s->failed ? OK : e;
}

/* ---- The editor ---- */

static void show(void)
{
    editor_show(&editing.editor);
}

/* False if it was ended from outside, and then what isn't saved is lost. */
static bool use_editor(Editing *s)
{
    EditorWish wish = EDITOR_GOES_ON;
    KshellKey key;

    while (wish != EDITOR_LEAVE) {
        if (!full_screen_key(&key, show))
            return false;
        if (key == KEY_NEW_SCREEN) {
            editor_resize(&s->editor, view_columns(), view_rows());
            continue;
        }
        wish = editor_key(&s->editor, key);
        if (wish == EDITOR_SAVE)
            save_text(s);
    }
    return true;
}

static int edit(Editing *s)
{
    Error e = terminal_open();

    if (e == OK)
        e = full_screen_begin(true);
    if (e != OK)
        return command_fail("edit", "the terminal", res2h_error_text(e));
    editor_open(&s->editor, name_of(s->path), s->text, s->size, view_columns(), view_rows());
    s->text = NULL;
    s->editor.read_only = s->read_only;
    if (s->is_new)
        snprintf(s->editor.message, sizeof s->editor.message, "new file");

    bool left = use_editor(s);

    full_screen_end();
    editor_close(&s->editor);
    e = close_block(s);
    s->block = NULL;
    if (e != OK)
        return command_fail("edit", s->word, res2h_error_text(e));
    return left ? 0 : RESULT_FAILED;
}

int command_edit(int count, char **args)
{
    Editing *s = &editing;

    if (count != 2)
        return command_usage("edit");
    if (!is_in_front || !stream_is_terminal(b2h_program_input(), "input") ||
        !stream_is_terminal(b2h_program_output(), "output")) {
        fprintf(stderr, "edit needs a terminal\n");
        return RESULT_FAILED;
    }
    s->word = args[1];
    if (!path_full("edit", s->word, s->path))
        return RESULT_FAILED;

    const char *problem = open_path(s);
    int result = problem ? command_fail("edit", s->word, problem) : edit(s);

    if (s->block)
        res2h_block_close(s->block);
    free(s->text);
    return result;
}
