/* What the files of `shell` share. What it does: doc/user/shell.md */
#ifndef SHELL_H
#define SHELL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../../kshell/key.h" /* also for what is built without the shell's folders: init, and a test */
#include "program-types.h" /* Stream */
#include "res2h/res2h.h"

#define PATH_SIZE 1024
#define COMMANDS_MOST 16 /* in one line: the most that the pty takes in `foreground` */

/* The results of what didn't come to run, or didn't end by itself. */
#define RESULT_FAILED 1
#define RESULT_USAGE 2

#define ESCAPE_MS 50 /* without a byte for so long, an ESC was the key, and not the start of a code */

/* ---- words.c: a line into commands, without the system ---- */

typedef struct {
    const char *text;
    const bool *wild; /* for each byte of it, whether it is a wildcard. NULL: none is */
} Word;

typedef struct {
    Word *words; /* the first is the command's name */
    int count;
    Word input, output, error; /* the files of < > 2>. Without a text: none */
    bool output_at_end;        /* >> */
} Command;

typedef struct {
    Command commands[COMMANDS_MOST]; /* each gives its output to the next one */
    int count;                       /* 0: an empty line */
    bool background;
    void *memory;
} Line;

/* Returns NULL, or what is wrong, and then there is nothing to free. */
const char *line_read(const char *text, Line *line);
void line_free(Line *line);

/* What is being typed at the end of a line, for Tab. */
typedef struct {
    size_t start;           /* where its last word begins in the text, with its quotes */
    Word word;              /* it, or "" after a space or a sign */
    bool quotes;            /* it has some */
    bool is_file;           /* after < > >> or 2> */
    int position;           /* in its command, unless it is a file: 0 is the command's name */
    const char *name, *first; /* of its command, if they are before it: the name and the first argument */
    void *memory;
} LineEnd;

/* False if nothing can come there, or there is no memory, and then there is nothing to free. */
bool line_read_end(const char *text, LineEnd *end);
void line_end_free(LineEnd *end);

/* Writes a word as it is typed in a line, between quotes if it needs them or `quotes`, in at most twice its size and
 * WORD_MORE bytes. is_whole: with the last quote, and a space. Returns the size; there is no zero. */
#define WORD_MORE 3
size_t word_write(const char *word, bool quotes, bool is_whole, char *to);

/* Whether a name fits a pattern of `size` bytes, a word or a part of it between two "/". */
bool name_fits(const char *name, const char *pattern, const bool *wild, size_t size);

/* ---- wildcards.c ---- */

typedef struct {
    char **items; /* each from malloc, and a NULL after the last, unless it is empty */
    int count, room;
} TextList;

/* Takes the text, which is from malloc; NULL is ERROR_NO_MEMORY. */
Error list_add(TextList *list, char *text);
void list_free(TextList *list);
void list_sort(TextList *list);

/* `start`, and then `size` bytes, from malloc. NULL: no memory. */
char *text_join(const char *start, const char *more, size_t size);

/* Adds what the word stands for: itself, or the paths that fit, sorted. ERROR_NOT_FOUND: none fits. */
Error word_expand(const Word *word, TextList *list);

/* ---- terminal.c: the settings of the pty that is the input ---- */

/* Finds it, if there is one. At the end of the shell it gets whole lines back. */
Error terminal_begin(void);

/* The others are only for when it is there. */
bool terminal_is_there(void);

/* For the shell, at its prompt: each key at once, and none shows by itself. */
void terminal_take(void);

/* For the programs in front: whole lines, which show. */
void terminal_give(void);
void terminal_set_front(const int *numbers, int count); /* Ctrl-C goes to them */

/* After them: all as it should be, whatever they left, and then as with terminal_take. */
void terminal_take_back(void);

unsigned terminal_columns(void);
unsigned terminal_rows(void);
Stream *terminal_size_changes(void); /* a message when there may be another size */

/* For one of the shell's own commands, which is a program of its own: finds the terminal, also when its input is another.
 * The two above need it. Only if is_in_front. */
Error terminal_open(void);

/* The other screen, empty, and each key at once; ctrl_c_as_key: Ctrl-C too. And all back. */
void terminal_take_screen(bool ctrl_c_as_key);
void terminal_leave_screen(void);

/* ---- full-screen.c: the keys of a command that takes the whole screen ---- */

/* After terminal_open. From here on "stop" doesn't end the command by itself. After an error nothing has changed. */
Error full_screen_begin(bool ctrl_c_as_key);
void full_screen_end(void);

/* The next key, or KEY_NEW_SCREEN for another size. `show` is called when no more keys wait, before waiting for one.
 * False: the command must end, because of a "stop" or since the terminal is gone. */
bool full_screen_key(KshellKey *key, void (*show)(void));

/* ---- typing.c ---- */

/* A line typed at the prompt, without its end, good until the next call. ERROR_STREAM_END: Ctrl-D, in an empty one. */
Error typing_read(const char **text);

/* ---- run.c ---- */

/* The shell starts itself with one of these, to run one of its own commands as a program. */
#define COMMAND "--command"
#define COMMAND_IN_FRONT "--command-in-front" /* is_in_front */

/* From here on "stop" ends the children too. The shell ends if it fails. */
Error run_begin(void);

/* Runs a line, waits for what is in front, and returns its result. What is wrong is said in `error`. */
int run_line(const char *text);

/* Tells of what ended in the background since the last time. */
void run_tell_ended(void);

/* Until there is something in the input, or in `other`, which can be NULL. It may also return OK before.
 * "stop" ends the shell meanwhile. */
Error run_wait_input(Stream *other, uint32_t limit_ms);

/* The next folder where programs are looked for, as a full path. *at is NULL before the first. False: no more. */
bool run_next_folder(const char **at, char folder[PATH_SIZE]);

/* ---- commands.c ---- */

typedef struct {
    const char *name, *usage; /* the usage without the name */
    const char *help;         /* one line */
    int (*run)(int count, char **args);
    bool inside; /* it changes the shell, so it runs in it, if it is alone and in front */
} OwnCommand;

/* NULL: no such command. */
const OwnCommand *command_find(const char *name);

/* Those of the table, by position. NULL after the last. */
const OwnCommand *command_at(int position);

/* Runs one here. args[0] is its name. */
int command_run(const OwnCommand *command, int count, char **args);

/* Says how it is used, in `error`. Returns RESULT_USAGE. */
int command_usage(const char *name);

/* Says "command: what: why" in `error`. Returns RESULT_FAILED. */
int command_fail(const char *command, const char *what, const char *why);

/* ---- paths.c: what the commands for files share ---- */

/* The full path of a word. After false, why was said. */
bool path_full(const char *command, const char *word, char full[PATH_SIZE]);

/* Also through links. */
bool path_is_folder(const char *full);

/* Whether the stream is this side, "input" or "output", of the program's terminal. */
bool stream_is_terminal(Stream *stream, const char *side);

/* Whether what is there opens as a database. */
bool path_is_database(const char *full);

/* Opens what is at the path of this word to read its text. NULL after saying why. */
Stream *path_open_text(const char *command, const char *word);

/* One read of a stream. The buffer, from malloc, grows for a longer message. */
typedef struct {
    char *bytes;
    size_t room;
} Buffer;
Error stream_read_piece(Stream *stream, Buffer *buffer, size_t *got);

/* Whether a terminal may get it. A line end and a tab are text, and so is the return before a line end. */
bool character_is_text(uint32_t character);

/* With commas: 1,234. */
void size_to_text(uint64_t size, char text[32]);

/* Asks in the terminal, and reads one key. Only `y` is true. */
bool terminal_confirm(const char *question);

/* ---- commands-files.c, commands-copy.c, commands-text.c, commands-edit.c, commands-more.c ---- */

int command_ls(int count, char **args);
int command_rm(int count, char **args);
int command_mkdir(int count, char **args);
int command_cp(int count, char **args);
int command_mv(int count, char **args);
int command_cat(int count, char **args);
int command_write(int count, char **args);
int command_edit(int count, char **args);
int command_more(int count, char **args);

/* What `cat` does with these paths, or with the input if there are none, for the command of this name. */
int text_copy(const char *command, int count, char **paths, bool force);

/* ---- commands-basic.c ---- */

int command_cd(int count, char **args);
int command_echo(int count, char **args);
int command_env(int count, char **args);
int command_exit(int count, char **args);
int command_help(int count, char **args);

/* ---- commands-database.c ---- */

int command_dbget(int count, char **args);
int command_dbset(int count, char **args);
int command_dbremove(int count, char **args);

/* ---- commands-programs.c ---- */

int command_ps(int count, char **args);
int command_kill(int count, char **args);

/* ---- toml.c: a database, or a part of it, as TOML ---- */

typedef struct Value Value;
struct Value {
    char *name; /* NULL in a list, and in the root */
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text;
    Value *items; /* of a list or object */
    size_t count;
};

/* Reads all that is inside this key, "" for all, into `value`, whose type is set. It is to be freed, also after an
 * error. */
Error value_load(Database *db, const char *inside, Value *value);
void value_free(Value *value);

/* Whether TOML can write it: it has no null. The root must also be an object. */
bool toml_can_write(const Value *value);
void toml_write_document(const Value *root);

/* A single value that isn't a list or object, as it is written after "=". */
void toml_write_simple(const Value *value);

/* Set for one of the shell's own commands that runs in front in the shell's terminal: it may take the keys. */
extern bool is_in_front;

/* Set by `exit`: the shell ends with the result of this line. */
extern bool must_exit;

#endif
