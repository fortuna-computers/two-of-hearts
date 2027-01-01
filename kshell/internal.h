/* Shared by the files of kshell/ (and test/kshell) only. Local variables stay small, and nothing here
 * allocates memory, but for the functions that say "not after a crash": the same code is to run then,
 * on what is left of a stack. */
#ifndef KSHELL_INTERNAL_H
#define KSHELL_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/graphics.h"
#include "input/key.h"
#include "utilities/font.h"
#include "key.h"
#include "platform.h"
#include "platform_limits.h"
#include "process.h"
#include "resolver/resource.h"
#include "utilities/utf8.h"

/* ---- Colors ---- */

/* The first 8 are the terminal's 30 to 37, the others its 90 to 97. */
typedef enum {
    COLOR_BLACK, COLOR_DARK_RED, COLOR_DARK_GREEN, COLOR_BROWN,
    COLOR_DARK_BLUE, COLOR_DARK_MAGENTA, COLOR_DARK_CYAN, COLOR_LIGHT_GRAY,
    COLOR_DARK_GRAY, COLOR_RED, COLOR_GREEN, COLOR_YELLOW,
    COLOR_BLUE, COLOR_MAGENTA, COLOR_CYAN, COLOR_WHITE,
} KshellColor;

#define COLOR_NORMAL COLOR_LIGHT_GRAY
#define COLOR_TITLE  COLOR_WHITE
#define COLOR_DIM    COLOR_DARK_GRAY
#define COLOR_ERROR  COLOR_RED
#define COLOR_FOUND  COLOR_YELLOW
/* Color never says something alone: the word is there too. */
#define COLOR_GOOD     COLOR_GREEN  /* works, done, connected */
#define COLOR_WARNING  COLOR_YELLOW /* works, but deserves a look */
#define COLOR_PROMPT   COLOR_GREEN
#define COLOR_NAME     COLOR_WHITE  /* what a line is about */
#define COLOR_FOLDER   COLOR_BLUE
#define COLOR_LINK     COLOR_CYAN
#define COLOR_PROGRAM  COLOR_GREEN  /* executable files */
#define COLOR_DEVICE   COLOR_BROWN  /* streams and blocks */
#define COLOR_DATABASE COLOR_MAGENTA
#define COLOR_SOURCE   COLOR_CYAN   /* who wrote a line of the log */

/* ---- The cable (cable.c) ---- */

/* Turns the bytes of a terminal into keys. All zeros at the start. */
typedef struct {
    enum { CABLE_TEXT, CABLE_ESCAPE, CABLE_CODE, CABLE_CODE_O } state;
    unsigned numbers[2]; /* of the code: ESC [ 24 ; 80 R */
    unsigned number;     /* which of them is being read; more are ignored */
    char partial[4];     /* the beginning of a character */
    size_t partial_size;
    unsigned rows, columns; /* the last size that the terminal told, or 0 */
} CableParser;

/* True if this byte completed a key. */
bool cable_parse(CableParser *p, unsigned char byte, KshellKey *key);

/* After a while without bytes: true if there was an ESC alone. */
bool cable_parse_silence(CableParser *p, KshellKey *key);

/* One character, one column: false for control characters, and for those that a terminal shows in
 * two columns or in none. */
bool cable_can_show(uint32_t character);

/* Asks the terminal for its size. */
void cable_open(void);
unsigned cable_columns(void);
unsigned cable_rows(void);
bool cable_read_key(KshellKey *key); /* never waits */

/* What the terminal can't show becomes "?". '\n' goes to the start of the next line. */
void cable_write(KshellColor color, const char *text, size_t size);
void cable_move(unsigned column, unsigned row); /* from 0 */
void cable_restart_line(void);                  /* empties it, and goes to its first column */
void cable_move_in_line(unsigned column);
void cable_clear(void); /* empties it all, and goes to its first row */

/* The answer to a script: its command and the output, between marks and without colors. */
void cable_answer(const char *command, const char *text, size_t size);

/* ---- The display (display.c) ---- */

/* Text on a screen in the text mode. */
typedef struct {
    Device *device;                /* NULL after a crash */
    const GraphicsDriver *crashed; /* then its crash calls are used */
    unsigned columns, rows;
    unsigned column, row; /* the cursor; column == columns after a full row, as in a terminal */
    bool failed;          /* a call of the device failed, and the log said it */
} Display;

/* Opens the text mode, empty, and writes on it from here on. ERROR_GONE: no mode was set. */
Error display_open(Display *d, Device *device);

/* The same after a crash, with the driver's crash calls. */
Error display_open_crashed(Display *d, const GraphicsDriver *driver);

/* As those of the cable. */
void display_write(Display *d, KshellColor color, const char *text, size_t size);
void display_move(Display *d, unsigned column, unsigned row);
void display_restart_line(Display *d);
void display_move_in_line(Display *d, unsigned column);
void display_clear(Display *d);

/* ---- The keyboards (keyboard.c) ---- */

typedef struct {
    const void *keyboard; /* only to compare */
    uint16_t key;         /* USB's number */
} HeldKey;

/* Turns the movements of keys, of all keyboards together, into what they mean. */
#define KEYBOARD_HELD 16 /* with more held at once, the others do nothing */
typedef struct {
    HeldKey held[KEYBOARD_HELD];
    unsigned held_count;
    const KeyLayout *layout;
    DeadKey dead;
    unsigned locks; /* LAYOUT_LOCK_ bits, those that are on */
    bool repeating; /* the last key that meant something is still held */
    HeldKey repeated;
    KshellKey repeated_as;
    uint64_t repeat_at_us;
} KeyboardParser;

/* Nothing is held, and Num Lock is on. */
void keyboard_parse_start(KeyboardParser *p, const KeyLayout *layout);

/* The layout of the keys from now on. */
void keyboard_parse_layout(KeyboardParser *p, const KeyLayout *layout);

/* True if this movement gives a key. */
bool keyboard_parse(KeyboardParser *p, const void *keyboard, uint16_t key, bool pressed,
                    uint64_t now_us, KshellKey *out);

/* Releases all that this keyboard held, or all keyboards if NULL. */
void keyboard_parse_gone(KeyboardParser *p, const void *keyboard);

/* True if the held key gives one more by now. */
bool keyboard_parse_time(KeyboardParser *p, uint64_t now_us, KshellKey *out);

void keyboard_init(void);
void keyboard_open(void); /* borrows them all */
void keyboard_close(void);
bool keyboard_read_key(KshellKey *key); /* never waits */

/* ---- Where kshell shows (view.c) ---- */

void view_prepare(void);
void view_open(void); /* all but the cable, which has its own cable_open */
void view_close(void);

/* The smaller of the places that told their size. It can change with KEY_NEW_SCREEN. */
unsigned view_columns(void);
unsigned view_rows(void);
KshellKey view_wait_key(void);
bool view_look_key(KshellKey *key); /* the same, but never waits */
bool view_read_key(KshellKey *key); /* nor touches the screen: without KEY_NEW_SCREEN */

/* In place of view_open after a kernel crash: from now on no lock and no device is used, and keys
 * come only from the cable. driver NULL: there is no screen. Without with_cable nothing goes to the
 * cable. False, with nothing done, if the driver's text mode doesn't open. */
bool view_open_crashed(const GraphicsDriver *driver, bool with_cable);

/* Whether kshell sets 960x540 on a screen with these modes and none set; otherwise 800x600. */
bool view_accepts_wide(const GraphicsMode *modes, unsigned count);

/* As those of the cable. */
void view_write(KshellColor color, const char *text, size_t size);
void view_print(KshellColor color, const char *text); /* up to its zero */
void view_move(unsigned column, unsigned row);
void view_restart_line(void);
void view_move_in_line(unsigned column);
void view_clear(void);

/* ---- The output of a command (output.c) ---- */

/* For the commands. What doesn't fit is dropped, and the output's last line says so. */
void kshell_print(KshellColor color, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* The lines that fill writes, such as log_read, in the colors of the log. It returns the size. It is
 * given half of the free room, since the marks of the colors need some too. */
void kshell_print_log(size_t (*fill)(char *buf, size_t size));

/* The output is to be shown from its end, if it is longer than the screen. */
void output_show_end(void);

void output_clear(void);

/* How many bytes still fit, the marks of colors included. */
size_t output_room(void);

/* Ends the output's last line. From here on nothing can be added. */
void output_finish(void);

/* Text with colors: a byte from COLOR_MARK on changes the color of what follows. */
typedef struct {
    const char *text;
    size_t size;
    bool show_end;
} OutputText;
OutputText output_text(void);

#define COLOR_MARK 0x10
#define COLOR_MARKS 16
static inline bool is_color_mark(char c)
{
    return c >= COLOR_MARK && c < COLOR_MARK + COLOR_MARKS;
}

/* Finds the end of the row of the screen that begins at from, and returns where the next one
 * begins. from isn't the end of the text. */
size_t text_row(const char *text, size_t size, size_t from, unsigned columns, size_t *end);
unsigned text_count_rows(const char *text, size_t size, unsigned columns);

/* Shows this part of a text, in its colors. */
void text_show(const char *text, size_t from, size_t to);

/* Shows its last rows, at most this many. */
void text_show_end(const char *text, size_t size, unsigned columns, unsigned rows);

/* ---- The line being typed (line.c) ---- */

#define LINE_BYTES 255
typedef struct {
    char text[LINE_BYTES + 1]; /* ends in a zero */
    size_t size, cursor;
    size_t first; /* the first byte that shows, when the line is wider than the screen */
    bool hidden;  /* each character shows as "*": a password */
} KshellLine;

/* The line isn't hidden after it. */
void line_set(KshellLine *line, const char *text);

/* At the cursor. False, and nothing changes, if it doesn't fit. */
bool line_insert(KshellLine *line, const char *text, size_t size);

/* The same, in place of what is from there to the cursor. */
bool line_replace(KshellLine *line, size_t from, const char *text, size_t size);

/* True if the text changed. */
bool line_key(KshellLine *line, KshellKey key);

/* The part that shows in a width over 0: from first up to *end. Returns the cursor's column,
 * which is less than width. */
unsigned line_visible(KshellLine *line, unsigned width, size_t *end);

/* Shows it in the present line of the screen, after a prompt. */
void line_show(KshellLine *line, KshellColor color, const char *prompt);

typedef struct {
    char lines[KSHELL_HISTORY_LINES][LINE_BYTES + 1];
    unsigned newest, count;
    unsigned browsing; /* 1: the newest one is in the line; 0: none */
    char draft[LINE_BYTES + 1]; /* what was being typed before browsing */
} KshellHistory;

/* Not empty lines, nor one like the newest. */
void history_add(KshellHistory *h, const char *text);
void history_up(KshellHistory *h, KshellLine *line);
void history_down(KshellHistory *h, KshellLine *line);

/* The line changed: it is a new one, wherever it came from. */
void history_changed(KshellHistory *h);

/* ---- The less mode (less.c) ---- */

typedef struct {
    const char *text; /* with colors */
    size_t size;
    unsigned columns, page; /* page: the rows of text on the screen */
    unsigned top, total;    /* in rows */
    size_t found, found_end; /* what the last search found; equal: nothing */
    bool typing;             /* what to search for */
    KshellLine search;
    const char *message; /* or NULL */
} Less;

/* rows and columns are the whole screen's. */
void less_open(Less *less, const char *text, size_t size, unsigned columns, unsigned rows,
               bool at_end);

/* The screen has another size now. What was at the top stays there, if it can. */
void less_resize(Less *less, unsigned columns, unsigned rows);

/* False if the key leaves. */
bool less_key(Less *less, KshellKey key);

void less_show(Less *less);

/* ---- The editor (editor.c). Not after a crash ---- */

#define EDITOR_LONGEST (1024 * 1024)

typedef enum { EDITOR_GOES_ON, EDITOR_SAVE, EDITOR_LEAVE } EditorWish;

typedef struct {
    const char *name;         /* for the last row */
    char *text;               /* UTF-8, on the heap; no zero at the end */
    size_t size, capacity;
    size_t cursor;            /* a byte, where a character begins; never inside a "\r\n" */
    unsigned line, lines;     /* of the cursor, from 1; all */
    unsigned column;          /* of the cursor in its line, from 0, with tabs as they show */
    unsigned wanted_column;   /* for Up and Down */
    size_t top;               /* where the first line that shows begins */
    unsigned top_line;        /* its number */
    unsigned left;            /* the first column that shows */
    unsigned columns, rows;   /* of the whole screen */
    bool changed, read_only;
    enum { EDITOR_TYPING, EDITOR_SEARCHING, EDITOR_ASKING } mode;
    KshellLine search;
    char *cut;                /* what Ctrl-K took */
    size_t cut_size, cut_capacity;
    bool cutting;             /* the last key was Ctrl-K: the next one adds */
    char message[80];         /* until the next key */
    /* Since the last editor_show, which showed from shown_top and shown_left: */
    bool all_changed;
    unsigned changed_line;    /* the only one that did, or 0 */
    size_t shown_top;
    unsigned shown_left;
} Editor;

/* text, from mem_alloc or NULL, is the editor's from here on. name must stay. rows and columns are
 * the whole screen's. */
void editor_open(Editor *e, const char *name, char *text, size_t size, unsigned columns,
                 unsigned rows);
void editor_close(Editor *e);

/* The screen has another size now, or is empty. */
void editor_resize(Editor *e, unsigned columns, unsigned rows);

/* What the key asks of the caller: to save the text (and set changed to false), or to leave. */
EditorWish editor_key(Editor *e, KshellKey key);

/* The last one, if there aren't so many. */
void editor_go_to_line(Editor *e, unsigned line);

/* Only what changed since the last time. */
void editor_show(Editor *e);

/* ---- Commands (command.c) ---- */

typedef struct {
    const char *name;
    const char *arguments; /* "NAME [BYTES]"; "BYTE..." is one or more, "[BYTE...]" any number */
    const char *help;
    bool after_crash; /* works then too */
    void (*run)(unsigned count, char **words); /* without the command's name */
    /* Candidate number n for the last word, which may be only begun; NULL after the last one, for
     * which nothing needs to be checked. One that ends in "." or "/" is only the beginning of a
     * word. It is used before the next call. Who asks for number 0 goes on until NULL. May be
     * NULL. */
    const char *(*complete)(unsigned count, char **words, unsigned n);
} KshellCommand;

/* A NULL ends the list of tables; a command without a name, each table. */
typedef const KshellCommand *const *CommandTables;
extern const KshellCommand *const kshell_commands[];
extern const KshellCommand basic_commands[]; /* commands-basic.c */
extern const KshellCommand parts_commands[]; /* commands-parts.c */
extern const KshellCommand check_commands[]; /* check.c */
extern const KshellCommand system_commands[]; /* commands-system.c */
extern const KshellCommand folders_commands[]; /* commands-folders.c */
extern const KshellCommand contents_commands[]; /* commands-contents.c */
extern const KshellCommand edit_commands[]; /* commands-edit.c */
extern const KshellCommand programs_commands[]; /* commands-programs.c */
extern const KshellCommand change_commands[]; /* commands-change.c */
extern const KshellCommand copy_commands[]; /* commands-copy.c */
extern const KshellCommand network_commands[]; /* commands-network.c */
extern const KshellCommand bluetooth_commands[]; /* commands-bluetooth.c */
extern const KshellCommand format_commands[]; /* commands-format.c */

/* Among those that ps shows. */
bool program_listed(int number);

#define MAX_WORDS (LINE_BYTES / 2 + 1)

/* Splits text, which is changed, and returns how many words. False: a quote doesn't end. */
bool split_words(char *text, char *words[MAX_WORDS], unsigned *count);

/* Its output, errors included, goes to kshell_print. */
void command_run(CommandTables tables, const char *line);

typedef enum {
    TAB_NOTHING,
    TAB_CHANGED,
    TAB_SEVERAL, /* nothing could be added, but command_list prints what the word may be */
} TabResult;

/* Tab. Completes the word at the cursor as far as its candidates agree, between quotes if it needs
 * them. */
TabResult command_complete(CommandTables tables, KshellLine *line);
void command_list(CommandTables tables, const KshellLine *line);

/* ---- Shared by commands (commands-system.c) ---- */

#define BYTES_IN_LINE 16

/* The rest of a line after its address: the bytes, at most BYTES_IN_LINE, in hexadecimal and as
 * letters. */
void print_bytes(const void *bytes, size_t size);

/* "4,182,016" (commands-folders.c). */
#define SIZE_TEXT_BYTES 32
void size_to_text(int64_t size, char text[SIZE_TEXT_BYTES]);

/* False for controls, but for tabs and the ends of lines, and for UTF8_INVALID (commands-contents.c). */
bool character_is_text(uint32_t character);

/* All of the text, in this base, or hexadecimal after "0x", at most this number. */
bool read_number(const char *text, int base, uint64_t most, uint64_t *number);

/* Its programs, not the kernel's modules, the lowest number first: the next after this one, or 0.
 * Start with 0. Only the newest KSHELL_PROGRAMS are seen. */
int kshell_program_after(int number);

/* The threads of one program, count of them, in a list that "ps" shares: until the next call of this
 * or of kshell_program_after. *more: those that didn't fit in it. */
const ProcessThreadInfo *kshell_list_program_threads(int number, size_t *count, size_t *more);

/* "waiting 40 s for the lock of /shared/list, held by process 15, thread 1", without an end of line.
 * For THREAD_WAITS_LOCK and THREAD_WAITS_THING. number: of the program whose thread waits. */
void kshell_print_wait(KshellColor color, int number, ProcessThreadDetails *details);

/* ---- check (check.c) ---- */

/* A stack used above this looks wrong, in percent: for "check", "ps" and "tasks". */
#define MOST_STACK 90

/* "check" tells of a thread that waits this long for a lock; a test lowers it. */
extern uint64_t kshell_lock_wait_limit_us;

/* ---- Values of databases (commands-change.c) ---- */

/* "set PATH KEY VALUE", for the command "set": its words. Says so itself if there was a crash. */
void set_key(unsigned count, char **words);

/* For KshellCommand.complete: the keys of the database at the path of the first word, or what they are
 * inside of. Not after a crash: nothing then. */
const char *complete_key(const char *path_word, const char *word, unsigned n);

/* ---- Paths (path.c) ---- */

#define PATH_BYTES 1024 /* with the zero, as in the resolver */

/* How long a command waits for what takes long to open, such as a connection. */
#define OPEN_LIMIT_MS 10000

/* From a word to a whole path, from the current folder: without ".", ".." and empty names, only as
 * text, so ".." after a link goes back to where the link is. False, after printing why: too long. */
bool path_of(const char *word, char path[PATH_BYTES]);

/* The same, without printing. */
bool path_join(const char *word, char path[PATH_BYTES]);

/* The folder that a path from path_of is in, and its last name, which is returned: "" for "/". */
const char *path_split(const char *path, char folder[PATH_BYTES]);

/* The current folder, "/" at first. It stays while kshell is closed. */
const char *path_folder(void);
void path_set_folder(const char *path); /* one from path_of */

/* "kshell> " in "/", or else with the folder: its end, if it takes over a third of the columns. Good
 * until the next call. */
const char *path_prompt(unsigned columns);

/* For KshellCommand.complete: what is in the folder of this word. Not after a crash: nothing then. */
const char *complete_path(const char *word, unsigned n);

/* The type of what is there, after following links. Not after a crash. */
Error path_type(const char *path, ResourceType *type);

/* "/sd/x: no such file or folder". Hides the controls of the path. */
void path_print_error(char *path, Error e);

/* Does the file's own name, not that of a link to it, end in this, such as ".json"? Not after a
 * crash. */
bool path_has_extension(const char *path, const char *extension);

/* ERROR_BAD_TEXT of a file: "/sd/x.toml, line 12: not valid TOML". Not after a crash. */
void path_print_bad_text(char *path, int line);

/* Control characters, which names may have, become "?". */
void path_hide_controls(char *text);
bool path_has_controls(const char *text);

/* ---- kshell.c ---- */

/* After the present command. */
void kshell_close(void);

/* thread_sleep, also after a crash, when no thread can sleep. */
void kshell_wait(uint32_t ms);

/* ---- alone.c ---- */

/* Ends the OS for good: every other thread is frozen where it is, and kshell goes on as after a
 * kernel crash, on an empty screen. part_after_crash is true from then on. Only from kshell's own
 * thread, as in next below: a frozen one couldn't read keys. Does nothing after a crash. */
void kshell_be_alone(void);

/* With the other threads frozen: opens the text mode on the first screen whose driver can start it
 * again. False if there is none. */
bool kshell_start_screen(bool with_cable);

/* ---- A command that goes on with keys (kshell.c) ---- */

/* From a command: when it ends, next runs in kshell's own thread, after what the command printed is
 * shown. It may read keys, use what is below, and print; it may call kshell_then again. */
void kshell_then(void (*next)(void));

/* The present command came from a script: nobody presses keys, and nothing may show but its
 * output. */
bool kshell_from_script(void);

/* Both run in kshell's own thread, while the work goes on in the other one. */
typedef struct {
    void (*show)(char *text, size_t size); /* how far it is, in one line */
    void (*cancel)(void);                  /* Ctrl-C: asks the work to end soon */
    bool esc_cancels;                      /* Esc too */
} KshellProgress;

/* The rest is only for next. */

/* Runs it in the other thread, and waits. If it seems stuck, asks about it with this name. progress
 * can be NULL. Not after a crash, when there is no other thread. */
void kshell_work(void (*function)(void), const char *name, const KshellProgress *progress);

/* Asks in one line, and erases it. True only for "y". Always false from a script. */
bool kshell_confirm(const char *question);

/* Reads a line after this question, and erases both. hidden: what is typed shows as "*". It isn't in the
 * history. False: Esc or Ctrl-C, or always from a script. */
bool kshell_ask_line(const char *question, KshellLine *answer, bool hidden);

/* Asks for a line, which stays on the screen. True only for exactly this word and Enter. Ctrl-C and
 * Ctrl-D are a "no". Always false from a script. */
bool kshell_confirm_word(const char *question, const char *word);

/* Shows this in the present line, in place of what it had, cut to the width. "" only erases it.
 * Nothing from a script. */
void kshell_show_line(const char *text);

/* What was typed until now doesn't count. */
void kshell_drop_keys(void);

/* The next key, or KEY_NEW_SCREEN. A script's line is dropped, without an answer. */
KshellKey kshell_wait_key(void);

/* Was a key pressed? It is dropped. Never waits. text is what kshell_show_line showed, for a new
 * screen. */
bool kshell_key_pressed(const char *text);

/* The same, but gives the key: KEY_SCRIPT for a script's line, which is dropped. */
bool kshell_look_key(KshellKey *key, const char *text);

/* On a new screen: the title and the last output. Below it comes the present line. */
void kshell_show_again(void);

/* The kernel's threads, count of them, in a list that all the commands share: until the next call. *more:
 * those that didn't fit in it. */
const ThreadInfo *kshell_list_threads(size_t *count, size_t *more);

/* ---- Opening without a keyboard (commands-bluetooth.c) ---- */

/* Shows what /dev/bluetooth/first_keyboard says to do, until there is a keyboard, or nothing more to wait for. Returns
 * the key that ended it sooner, KEY_SCRIPT too, or 0. At once if there is a keyboard. Not after a crash. */
KshellKey kshell_wait_keyboard(void);

/* ---- */

/* From the title to the end of the session: runs "check", then the lines that are typed. After a
 * crash it never ends. */
void kshell_run(void (*show_title)(void));

/* "Two of Hearts 62afaea, 0:12:31 since the start" */
void kshell_show_version(void);

#endif
