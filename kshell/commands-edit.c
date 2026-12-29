/* "edit": the editor (editor.c) on what is at a path. Opening, saving and closing may get stuck, so they
 * run in the other thread; the keys come to kshell's own. Not after a crash. */
#include <stdio.h>

#include "block.h"
#include "internal.h"
#include "platform.h"
#include "resolver/json.h"
#include "resolver/toml.h"
#include "utilities/utf8.h"

/* From the command to the end of the editor. */
typedef struct {
    char path[PATH_BYTES];
    char folder[PATH_BYTES]; /* the one that it is in */
    const char *name;        /* in path */
    Block *block; /* open from the start to the end, so that a save of a database changes only what was
                   * edited. NULL: a new file, not saved yet */
    bool is_database; /* one of a module, not a file */
    bool read_only;
    char *text; /* until the editor takes it */
    size_t size;
    Editor editor;
    bool saved; /* the last save worked */
    Error error; /* of the last save, or of the close */
    int bad_line; /* that isn't valid TOML or JSON, or 0; also after a save that worked */
} Editing;

static Editing *editing;

/* ---- Opening, in the command ---- */

/* False, after printing why, if edit isn't for what is there. *is_new: nothing is, but its folder. */
static bool check_type(Editing *s, bool *is_new)
{
    ResourceType type = RESOURCE_FILE;
    Error e = path_type(s->path, &type);

    *is_new = e == ERROR_FILE_NOT_FOUND;
    if (*is_new) {
        e = path_type(s->folder, &type);
        if (e == OK && type != RESOURCE_FOLDER)
            e = ERROR_FILE_NOT_FOLDER;
    } else if (e == OK && type != RESOURCE_FILE && type != RESOURCE_DATABASE) {
        kshell_print(COLOR_ERROR, "edit is for files and databases\n");
        return false;
    }
    if (e != OK)
        path_print_error(s->path, e);
    s->is_database = type == RESOURCE_DATABASE;
    return e == OK;
}

static Error open_block(Editing *s)
{
    Error e = block_open(s->path, OPEN_WRITE, &s->block);

    if (e != ERROR_FILE_READ_ONLY)
        return e;
    s->read_only = true;
    return block_open(s->path, OPEN_READ, &s->block);
}

static Error read_text(Editing *s, uint64_t size)
{
    size_t got;
    Error e = OK;

    if (mem_free_size() < MEMORY_KEPT_FREE + size)
        return ERROR_NO_MEMORY;
    s->text = mem_alloc(size > 0 ? (size_t)size : 1);
    if (!s->text)
        return ERROR_NO_MEMORY;
    while (s->size < size) {
        e = block_read(s->block, s->size, s->text + s->size, (size_t)size - s->size, &got);
        if (e != OK || got == 0)
            break;
        s->size += got;
    }
    return e;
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

/* False after printing why. */
static bool load(Editing *s)
{
    const char *problem = NULL;
    uint64_t size = 0;
    Error e = open_block(s);

    if (e == OK)
        e = block_size(s->block, &size);
    if (e == OK && size > EDITOR_LONGEST)
        problem = "over 1 MB, too long for edit";
    else if (e == OK)
        e = read_text(s, size);
    if (e != OK) {
        path_print_error(s->path, e);
        return false;
    }
    if (!problem && !is_text(s->text, s->size))
        problem = "not text; hexdump shows its bytes";
    if (!problem)
        return true;
    path_hide_controls(s->path);
    kshell_print(COLOR_ERROR, "%s: %s\n", s->path, problem);
    return false;
}

/* ---- Saving and closing, in the other thread ---- */

static bool is_json(const Editing *s)
{
    return !s->is_database && path_has_extension(s->path, ".json");
}

static Error write_text(Editing *s)
{
    const Editor *editor = &s->editor;
    uint64_t size;
    Error e = block_size(s->block, &size);

    /* Before the text: if it doesn't fit, the old one is still whole. */
    if (e == OK && size != editor->size)
        e = block_resize(s->block, editor->size);
    if (e == OK && editor->size > 0)
        e = block_write(s->block, 0, editor->text, editor->size, NULL);
    return e == OK ? block_flush(s->block, &s->bad_line) : e;
}

/* The resolver takes the text of a file that nobody has open as a database without reading it. */
static void find_mistake(Editing *s)
{
    const char *text = s->editor.size > 0 ? s->editor.text : "";
    bool json = is_json(s);
    Node *root;

    if (s->is_database || (!json && !path_has_extension(s->path, ".toml")))
        return;
    if ((json ? json_read : toml_read)(text, s->editor.size, MEMORY_KEPT_FREE, &root, &s->bad_line) == OK)
        node_free(root);
}

static void save(void)
{
    Editing *s = editing;

    s->error = OK;
    s->bad_line = 0;
    if (!s->block)
        s->error = block_open(s->path, OPEN_WRITE | OPEN_NEW, &s->block);
    if (s->error == OK)
        s->error = write_text(s);
    s->saved = s->error == OK;
    if (s->saved)
        find_mistake(s);
}

/* What a database refused isn't tried again. */
static void close_block(void)
{
    Editing *s = editing;

    if (!s->block)
        s->error = OK;
    else
        s->error = s->saved ? block_close(s->block) : block_abandon(s->block);
    s->block = NULL;
}

/* ---- The editor, in kshell's thread ---- */

static void open_editor(Editing *s)
{
    unsigned rows = view_rows();

    editor_open(&s->editor, s->name, s->text, s->size, view_columns(), rows);
    s->text = NULL;
    s->editor.read_only = s->read_only;
    if (!s->block)
        snprintf(s->editor.message, sizeof s->editor.message, "new file");
    for (unsigned i = 1; i < rows; i++) /* what is on the screen goes up, instead of being lost */
        view_print(COLOR_NORMAL, "\n");
}

/* Where a question about something stuck shows too. */
static void empty_last_row(const Editor *editor)
{
    view_move(0, editor->rows - 1);
    view_restart_line();
}

static void say_how_it_went(Editing *s)
{
    Editor *editor = &s->editor;
    const char *format = is_json(s) ? "JSON" : "TOML";
    char size[SIZE_TEXT_BYTES];

    if (s->saved)
        editor->changed = false;
    if (s->bad_line > 0) {
        snprintf(editor->message, sizeof editor->message, "%s line %d isn't valid %s",
                 s->saved ? "saved, but" : "not saved:", s->bad_line, format);
        editor_go_to_line(editor, (unsigned)s->bad_line);
    } else if (s->saved) {
        size_to_text((int64_t)editor->size, size);
        snprintf(editor->message, sizeof editor->message, "saved, %s byte%s", size,
                 editor->size == 1 ? "" : "s");
    } else {
        snprintf(editor->message, sizeof editor->message, "not saved: %s", error_text(s->error));
    }
}

static void save_text(Editing *s)
{
    empty_last_row(&s->editor);
    kshell_show_line("Saving");
    kshell_work(save, "saving", NULL);
    say_how_it_went(s);
}

static void use_editor(Editing *s)
{
    EditorWish wish = EDITOR_GOES_ON;

    while (wish != EDITOR_LEAVE) {
        editor_show(&s->editor);
        KshellKey key = kshell_wait_key();
        if (key == KEY_NEW_SCREEN) {
            editor_resize(&s->editor, view_columns(), view_rows());
            continue;
        }
        wish = editor_key(&s->editor, key);
        if (wish == EDITOR_SAVE)
            save_text(s);
    }
}

static void edit(void)
{
    Editing *s = editing;

    open_editor(s);
    use_editor(s);
    empty_last_row(&s->editor); /* the page stays, and the prompt comes below it */
    editor_close(&s->editor);
    kshell_work(close_block, "closing", NULL);
    if (s->error != OK)
        path_print_error(s->path, s->error);
    mem_free(s);
    editing = NULL;
}

/* ---- The command ---- */

/* False after printing why. Then what it opened and allocated must still be given back. */
static bool prepare(Editing *s, const char *word)
{
    bool is_new;

    if (!path_of(word, s->path))
        return false;
    s->name = path_split(s->path, s->folder);
    return check_type(s, &is_new) && (is_new || load(s));
}

static void run_edit(unsigned count, char **words)
{
    (void)count;
    if (kshell_from_script()) {
        kshell_print(COLOR_ERROR, "edit needs a person\n");
        return;
    }
    Editing *s = mem_alloc(sizeof *s);
    if (!s) {
        kshell_print(COLOR_ERROR, "%s\n", error_text(ERROR_NO_MEMORY));
        return;
    }
    *s = (Editing){ 0 };
    if (prepare(s, words[0])) {
        editing = s;
        kshell_then(edit);
        return;
    }
    if (s->block)
        block_abandon(s->block);
    mem_free(s->text);
    mem_free(s);
}

static const char *complete_edit(unsigned count, char **words, unsigned n)
{
    return count == 1 ? complete_path(words[0], n) : NULL;
}

const KshellCommand edit_commands[] = {
    { "edit", "PATH", "opens the editor, for a file or database", false, run_edit, complete_edit },
    { 0 },
};
