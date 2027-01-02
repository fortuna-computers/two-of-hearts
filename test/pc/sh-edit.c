/* The typing of `sh`, programs/sh/sh_edit.c and sh_complete.c, alone: with the PC's own C library, GCC's checks of memory,
 * and no kernel. The tests are those of Ace of Clubs, and in the style of its files. With a terminal:
 * test/programs/sh-typing.c. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../programs/sh/sh_complete.h"
#include "../../programs/sh/sh_edit.h"

static int failures;

static void check(bool good, int line, const char *what)
{
    if (good)
        return;
    failures++;
    printf("sh-edit.c:%d: %s\n", line, what);
}
#define CHECK(condition) check((condition), __LINE__, #condition)

static char screen[65536];
static size_t screen_len;

static void out(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    memcpy(screen + screen_len, text, len);
    screen_len += len;
    screen[screen_len] = '\0';
}

static void clear_screen_log(void)
{
    screen_len = 0;
    screen[0] = '\0';
}

static sh_edit_t ed;

// A new one. The history of the last goes, which sh keeps until it ends.
static void start_editor(void (*to)(void *ctx, const char *text, size_t len))
{
    for (int i = 0; i < SH_HISTORY; i++)
        free(ed.history[i]);
    sh_edit_init(&ed, to, NULL);
}

static sh_edit_result_t type(const char *keys)
{
    sh_edit_result_t r = EDIT_MORE;
    for (; *keys != '\0'; keys++)
        r = sh_edit_key(&ed, (unsigned char)*keys);
    return r;
}

static void fresh(void)
{
    start_editor(out);
    clear_screen_log();
    sh_edit_begin(&ed, "$ ");
}

static void check_line(const char *expected)
{
    if (strcmp(ed.line, expected) != 0) {
        printf("line: expected \"%s\", got \"%s\"\n", expected, ed.line);
        failures++;
    }
}

static void check_screen_has(const char *text)
{
    if (strstr(screen, text) == NULL) {
        printf("screen lacks \"%s\"; it is \"%s\"\n", text, screen);
        failures++;
    }
}

static void test_typing_and_enter(void)
{
    fresh();
    CHECK(type("ls -l") == EDIT_MORE);
    check_line("ls -l");
    CHECK(type("\r") == EDIT_LINE);
    check_line("ls -l");
}

static void test_cursor_and_delete(void)
{
    fresh();
    type("helo");
    type("\033[D");        // left: before 'o'
    type("l");
    check_line("hello");
    type("\033[3~");       // Delete: the 'o'
    check_line("hell");
    type("\177");          // Backspace
    check_line("hel");
    type("\001X");         // Ctrl-A, insert at start
    check_line("Xhel");
    type("\005!");         // Ctrl-E
    check_line("Xhel!");
    type("\001\013");      // Ctrl-A, Ctrl-K: kill to end
    check_line("");
    type("abc\033[D\025"); // Ctrl-U kills before the cursor
    check_line("c");
}

static void test_utf8_cursor(void)
{
    fresh();
    type("caf\xc3\xa9");
    type("\033[D");   // one left: before the whole é
    type("X");
    check_line("cafX\xc3\xa9");
    type("\033[C\177");   // right, then Backspace erases the whole é
    check_line("cafX");
}

static void test_history(void)
{
    fresh();
    type("one\r");
    sh_edit_begin(&ed, "$ ");
    type("two\r");
    sh_edit_begin(&ed, "$ ");
    type("two\r");   // same as the last: not added twice
    sh_edit_begin(&ed, "$ ");
    type("\r");      // blank: not added
    sh_edit_begin(&ed, "$ ");
    type("dra");
    type("\033[A");
    check_line("two");
    type("\033[A");
    check_line("one");
    type("\033[A");   // at the oldest: stays
    check_line("one");
    type("\033[B");
    check_line("two");
    type("\033[B");
    check_line("dra");   // back to what was being typed
    type("\033[B");
    check_line("dra");
}

static void test_history_drops_oldest(void)
{
    fresh();
    for (int i = 0; i < SH_HISTORY + 5; i++) {
        char text[16];
        snprintf(text, sizeof text, "cmd%d\r", i);
        type(text);
        sh_edit_begin(&ed, "$ ");
    }
    for (int i = 0; i < SH_HISTORY + 3; i++)
        type("\033[A");
    check_line("cmd5");
}

static void test_ctrl_keys(void)
{
    fresh();
    type("abc");
    CHECK(type("\004") == EDIT_MORE);   // Ctrl-D with text: delete under cursor (none at end)
    check_line("abc");
    type("\003");                         // Ctrl-C: line dropped
    check_line("");
    check_screen_has("^C\n");
    CHECK(type("\004") == EDIT_EOF);     // Ctrl-D on an empty line
}

static void test_ctrl_l(void)
{
    fresh();
    type("ls");
    clear_screen_log();
    type("\014");
    check_screen_has("\033[H\033[2J");
    check_screen_has("$ ls");   // prompt and line drawn again, on the cleared screen
    check_line("ls");
}

static void test_line_full(void)
{
    fresh();
    for (int i = 0; i < SH_LINE_MAX + 10; i++)
        type("a");
    CHECK(strlen(ed.line) == SH_LINE_MAX - 2);
}

// The longest line, 4,094 bytes, is drawn and given whole. One more key only
// rings, at its end and in the middle.
static void test_longest_line(void)
{
    fresh();
    for (int i = 0; i < SH_LINE_MAX - 2; i++)
        sh_edit_key(&ed, (unsigned char)('a' + i % 26));
    CHECK(ed.len == 4094 && ed.cursor == 4094);
    clear_screen_log();
    type("Z");
    CHECK(strcmp(screen, "\a") == 0 && ed.len == 4094);
    type("\001");
    clear_screen_log();
    type("Z");
    CHECK(strcmp(screen, "\a") == 0 && ed.line[0] == 'a' && ed.len == 4094);
    clear_screen_log();
    type("\014");   // drawn again
    const char *drawn = strstr(screen, "$ a");
    CHECK(drawn != NULL && strncmp(drawn + 2, ed.line, 4094) == 0);
    CHECK(type("\r") == EDIT_LINE);
    CHECK(strlen(ed.line) == 4094 && ed.line[4093] == 'a' + 4093 % 26);
    sh_edit_begin(&ed, "$ ");
    type("\033[A");   // and it is remembered whole
    CHECK(ed.len == 4094);
}

// --- Completion, in a scratch directory ---------------------------------------

static void touch(const char *path)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    fclose(f);
}

static void test_completion(void)
{
    char dir[] = "/tmp/sh_edit_test_XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    CHECK(chdir(dir) == 0);
    mkdir("docs", 0777);
    mkdir("data", 0777);
    touch("docs/readme.txt");
    touch("docs/notes.txt");
    touch("a file");
    touch("prog");
    chmod("prog", 0755);   // commands complete only if executable
    touch("zdata");        // not executable: files complete it, commands do not
    touch(".hidden");
    setenv("PATH", "/nonexistent", 1);

    // A program in the current folder is no command, as sh doesn't look there.
    fresh();
    type("pro\t");
    check_line("pro");
    setenv("PATH", dir, 1);

    // A unique file name completes, with a space after it.
    fresh();
    type("cat zd\t");
    check_line("cat zdata ");

    // A directory completes with '/' and no space.
    fresh();
    type("ls docs\t");
    check_line("ls docs/");

    // Several matches: the common prefix, then a bell, then the list on a second Tab.
    fresh();
    type("ls d\t");
    check_line("ls d");
    check_screen_has("\a");
    clear_screen_log();
    type("\t");
    check_screen_has("data/");
    check_screen_has("docs/");
    fresh();
    type("cat docs/\t\t");   // a list shows names, not whole paths
    check_screen_has("notes.txt");
    CHECK(strstr(screen, "\n docs/") == NULL && strstr(screen, "docs/notes.txt  ") == NULL);
    fresh();
    type("ls d\t\t");
    check_line("ls d");
    type("a\t");
    check_line("ls data/");

    // Every built-in completes as a command name.
    fresh();
    type("shi\t");
    check_line("shift ");

    // Into a directory.
    fresh();
    type("cat docs/n\t");
    check_line("cat docs/notes.txt ");

    // Names with spaces are escaped.
    fresh();
    type("cat a\t");
    check_line("cat a\\ file ");

    // Hidden files only when asked for.
    fresh();
    type("cat .h\t");
    check_line("cat .hidden ");
    fresh();
    type("cat \t\t");
    CHECK(strstr(screen, ".hidden") == NULL);

    // The first word is a command: built-ins and programs, not directories.
    fresh();
    type("pw\t");
    check_line("pwd ");
    fresh();
    type("pro\t");
    check_line("prog ");
    fresh();
    type("zd\t");
    check_line("zd");   // `zdata` is not executable: not a command
    fresh();
    type("da\t");
    check_line("da");   // `data` is a directory: not a command

    // After | and ; the next word is a command again; after > a file.
    fresh();
    type("cat x | pr\t");
    check_line("cat x | prog ");
    fresh();
    type("echo > pr\t");
    check_line("echo > prog ");

    // Nothing matches: bell, line untouched. Quoted words are left alone.
    fresh();
    type("cat zzz\t");
    check_line("cat zzz");
    check_screen_has("\a");
    fresh();
    type("cat 'pr\t");
    check_line("cat 'pr");

    // Completion in the middle of a line works on the word before the cursor.
    fresh();
    type("cat pr world\033[D\033[D\033[D\033[D\033[D\033[D\t");
    check_line("cat prog  world");

    // From another folder too.
    CHECK(chdir("/") == 0);
    fresh();
    type("pro\t");
    check_line("prog ");

    CHECK(system("/bin/rm -rf /tmp/sh_edit_test_*") == 0);
}

// --- Wrapped lines, on a fake 10-column screen ---------------------------------

#define FAKE_COLS 10
#define FAKE_ROWS 40

typedef struct {
    char cell[FAKE_ROWS][FAKE_COLS * 4 + 1];   // each row's text, UTF-8
    size_t used[FAKE_ROWS];                    // characters on the row
    size_t row, col;
    bool pending;                              // wrote the last column: the next char wraps first
} fake_t;

static fake_t fake;

// Keep the first col characters of a row (test characters are ASCII or 2 bytes).
static void fake_cut(size_t row, size_t col)
{
    size_t bytes = 0, chars = 0;
    while (chars < col && chars < fake.used[row]) {
        bytes += (unsigned char)fake.cell[row][bytes] >= 0xc0 ? 2 : 1;
        chars++;
    }
    fake.cell[row][bytes] = '\0';
    fake.used[row] = chars;
}

static void fake_append(unsigned char c)
{
    size_t n = strlen(fake.cell[fake.row]);
    fake.cell[fake.row][n] = (char)c;
    fake.cell[fake.row][n + 1] = '\0';
}

static void fake_csi(char final, size_t n)
{
    fake.pending = false;
    switch (final) {
    case 'A': fake.row = n > fake.row ? 0 : fake.row - n; break;
    case 'B': fake.row = fake.row + n >= FAKE_ROWS ? FAKE_ROWS - 1 : fake.row + n; break;
    case 'C': fake.col = fake.col + n >= FAKE_COLS ? FAKE_COLS - 1 : fake.col + n; break;
    case 'D': fake.col = n > fake.col ? 0 : fake.col - n; break;
    case 'K': fake_cut(fake.row, fake.col); break;
    case 'J':
        fake_cut(fake.row, fake.col);
        for (size_t r = fake.row + 1; r < FAKE_ROWS; r++)
            fake_cut(r, 0);
        break;
    case 'H': fake.row = fake.col = 0; break;
    default: break;
    }
}

static void fake_char(unsigned char c)
{
    if ((c & 0xc0) == 0x80) {   // a tail byte belongs to the character before it
        fake_append(c);
        return;
    }
    if (fake.pending) {
        fake.col = 0;
        if (fake.row + 1 < FAKE_ROWS)
            fake.row++;
        fake.pending = false;
    }
    fake_cut(fake.row, fake.col);
    while (fake.used[fake.row] < fake.col) {
        fake_append(' ');
        fake.used[fake.row]++;
    }
    fake_append(c);
    fake.used[fake.row]++;
    if (fake.col + 1 == FAKE_COLS)
        fake.pending = true;
    else
        fake.col++;
}

static void fake_out(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    static int esc;   // 0 none, 1 after ESC, 2 inside a CSI
    static char params[16];
    static size_t plen;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)text[i];
        if (esc == 1) {
            esc = c == '[' ? 2 : 0;
            plen = 0;
        } else if (esc == 2) {
            if (c >= 0x40) {
                params[plen] = '\0';
                fake_csi((char)c, plen > 0 ? (size_t)atoi(params) : 1);
                esc = 0;
            } else if (plen + 1 < sizeof params) {
                params[plen++] = (char)c;
            }
        } else if (c == 0x1b) {
            esc = 1;
        } else if (c == '\r') {
            fake.col = 0;
            fake.pending = false;
        } else if (c == '\n') {
            if (fake.row + 1 < FAKE_ROWS)
                fake.row++;
            fake.col = 0;   // the tty's ONLCR turns \n into \r\n
            fake.pending = false;
        } else if (c >= 0x20 || c == 0x80) {
            fake_char(c);
        }   // other control bytes (\a) do nothing
    }
}

// A blank screen and a new line, keeping the editor's history.
static void wnewline(void)
{
    memset(&fake, 0, sizeof fake);
    sh_edit_begin(&ed, "$ ");
}

static void wfresh(void)
{
    memset(&fake, 0, sizeof fake);
    start_editor(fake_out);
    sh_edit_set_columns(&ed, FAKE_COLS);
    sh_edit_begin(&ed, "$ ");
}

static void check_at(size_t row, size_t col)
{
    if (fake.row != row || fake.col != col || fake.pending) {
        printf("cursor: expected (%zu, %zu), got (%zu, %zu)%s\n", row, col, fake.row, fake.col,
               fake.pending ? " pending" : "");
        failures++;
    }
}

static void check_pending_at(size_t row, size_t col)
{
    if (fake.row != row || fake.col != col || !fake.pending) {
        printf("cursor: expected (%zu, %zu) pending, got (%zu, %zu)%s\n", row, col, fake.row, fake.col,
               fake.pending ? " pending" : "");
        failures++;
    }
}

static void check_row(size_t row, const char *text)
{
    if (strcmp(fake.cell[row], text) != 0) {
        printf("row %zu: expected \"%s\", got \"%s\"\n", row, text, fake.cell[row]);
        failures++;
    }
}

static void test_wrap_typing(void)
{
    wfresh();
    type("abcdefghijklmno");   // 15 characters
    check_row(0, "$ abcdefgh");
    check_row(1, "ijklmno");
    check_at(1, 7);
}

static void test_wrap_left_right(void)
{
    wfresh();
    type("abcdefghijklmno");
    for (int i = 0; i < 8; i++)
        type("\033[D");
    check_at(0, 9);
    CHECK(ed.cursor == 7);
    for (int i = 0; i < 8; i++)
        type("\033[C");
    check_at(1, 7);
    for (int i = 0; i < 7; i++)
        type("\033[D");
    check_at(1, 0);
    type("\033[D");
    check_at(0, 9);
}

static void test_wrap_exact_fill(void)
{
    wfresh();
    type("abcdefgh");   // prompt + 8 = 10 columns
    check_pending_at(0, 9);
    type("i");
    check_at(1, 1);
    check_row(1, "i");
    wfresh();
    type("abcdefghijklmnopqr");   // 18: two full rows
    check_pending_at(1, 9);
    type("\177");
    check_at(1, 9);
    check_row(1, "ijklmnopq");
}

static void test_wrap_home_end(void)
{
    wfresh();
    type("abcdefghijklmnopqrstuvwxy");   // 25: three rows
    type("\001");
    check_at(0, 2);
    type("\005");
    check_at(2, 7);
    type("\033[H");
    check_at(0, 2);
    type("\033[F");
    check_at(2, 7);
}

static void test_wrap_history(void)
{
    wfresh();
    type("abcdefghijklmnopqrstuvwxy\r");
    wnewline();
    type("abc\r");
    wnewline();
    type("\033[A\033[A");   // the long line again
    check_row(0, "$ abcdefgh");
    check_row(1, "ijklmnopqr");
    check_row(2, "stuvwxy");
    check_at(2, 7);
    type("\033[B");         // the short one: the other rows are cleared
    check_row(0, "$ abc");
    check_row(1, "");
    check_row(2, "");
    check_at(0, 5);
}

static void test_wrap_backspace_across_rows(void)
{
    wfresh();
    type("abcdefghi");   // 9: row 1 holds "i"
    type("\033[D");      // before 'i'... cursor at row 1, col 0
    check_at(1, 0);
    type("\177");        // erases 'h' at the end of row 0
    check_row(0, "$ abcdefgi");
    check_row(1, "");
    check_at(0, 9);
}

static void test_wrap_insert_in_middle(void)
{
    wfresh();
    type("abcdefghijklm");   // 13
    type("\001\033[C\033[C");   // after "ab"
    type("X");
    check_row(0, "$ abXcdefg");
    check_row(1, "hijklm");
    check_at(0, 5);
}

static void test_wrap_kill(void)
{
    wfresh();
    type("abcdefghijklmnopqrstuvwxy");
    type("\025");   // Ctrl-U from the end
    check_row(0, "$ ");
    check_row(1, "");
    check_row(2, "");
    check_at(0, 2);
    type("abcdefghijklmnopqrstuvwxy\001\033[C\033[C\033[C\013");   // Ctrl-K after "abc"
    check_row(0, "$ abc");
    check_row(1, "");
    check_row(2, "");
    check_at(0, 5);
}

static void test_wrap_enter_from_first_row(void)
{
    wfresh();
    type("abcdefghijklmnopqrstuvwxy");
    type("\001");
    CHECK(type("\r") == EDIT_LINE);
    check_at(3, 0);
    check_row(2, "stuvwxy");
}

// The bytes sent for plain typing are the typed bytes.
static void test_plain_echo(void)
{
    char line[101];
    memset(line, 'a', 100);
    line[100] = '\0';
    fresh();
    sh_edit_set_columns(&ed, 80);
    clear_screen_log();
    type(line);
    CHECK(strcmp(screen, line) == 0);

    fresh();
    sh_edit_set_columns(&ed, 10);
    clear_screen_log();
    const char *utf8 = "\303\251\303\251\303\251\303\251\303\251\303\251\303\251\303\251\303\251\303\251";
    type(utf8);
    CHECK(strcmp(screen, utf8) == 0);
}

static void test_prompt_has_no_tail(void)
{
    fresh();
    size_t n = strlen(screen);
    CHECK(n >= 2 && strcmp(screen + n - 2, "$ ") == 0);
}

static void test_enter_sends_only_newline(void)
{
    fresh();
    type("ls");
    clear_screen_log();
    CHECK(type("\r") == EDIT_LINE);
    CHECK(strcmp(screen, "\n") == 0);
}

static void test_wrap_pending_left_right(void)
{
    wfresh();
    type("abcdefgh");
    check_pending_at(0, 9);
    type("\033[D");   // onto the last character
    check_at(0, 9);
    CHECK(ed.cursor == 7);
    type("\033[C");   // back to the end: pending again, nothing else drawn
    check_pending_at(0, 9);
    type("i");
    check_row(0, "$ abcdefgh");
    check_row(1, "i");
    check_at(1, 1);
    wfresh();
    type("abcdefgh\033[D");
    type("X");
    check_row(0, "$ abcdefgX");
    check_row(1, "h");
}

static void test_wrap_enter_from_pending(void)
{
    wfresh();
    type("abcdefgh");
    CHECK(type("\r") == EDIT_LINE);
    check_at(1, 0);   // no blank row
}

static void test_wrap_default_width(void)
{
    fresh();   // the plain log; sh_edit_init's width is 80
    sh_edit_set_columns(&ed, 0);
    type("abcdefghijklmnopqrstuvwxyzabcd");   // 30 characters: stays on one row
    CHECK(strstr(screen, "\r\n") == NULL);
    CHECK(ed.cursor_row == 0);
}

static void test_wrap_utf8(void)
{
    wfresh();
    type("\303\251\303\251\303\251\303\251\303\251\303\251\303\251\303\251\303\251");   // 9 x é
    check_row(0, "$ \303\251\303\251\303\251\303\251\303\251\303\251\303\251\303\251");
    check_row(1, "\303\251");
    check_at(1, 1);
    type("\033[D\033[D");
    check_at(0, 9);
}

// Each key's output reaches the terminal in one out() call.
static int out_calls;
static char last_call[8192];

static void counting_out(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    out_calls++;
    memcpy(last_call, text, len);
    last_call[len] = '\0';
}

static void test_one_write_per_key(void)
{
    start_editor(counting_out);
    sh_edit_begin(&ed, "$ ");
    type("abc");
    out_calls = 0;
    sh_edit_key(&ed, 0x7f);   // Backspace
    CHECK(out_calls == 1);
    CHECK(strstr(last_call, "\033[J") != NULL && strstr(last_call, "$ ab") != NULL);
    out_calls = 0;
    sh_edit_key(&ed, 0x15);   // Ctrl-U
    CHECK(out_calls == 1);
    out_calls = 0;
    sh_edit_key(&ed, 0x0c);   // Ctrl-L
    CHECK(out_calls == 1);
    type("xy");
    out_calls = 0;
    sh_edit_key(&ed, 0x1b);
    sh_edit_key(&ed, '[');
    CHECK(out_calls == 0);   // nothing to show for the start of a sequence
    sh_edit_key(&ed, 'D');    // Left
    CHECK(out_calls == 1);
    out_calls = 0;
    sh_edit_key(&ed, 0x0d);   // Enter
    CHECK(out_calls == 1);
}

static void test_long_line_comes_out_whole(void)
{
    start_editor(out);
    clear_screen_log();
    sh_edit_begin(&ed, "$ ");
    for (int i = 0; i < 300; i++)
        sh_edit_key(&ed, (unsigned char)('a' + i % 26));
    clear_screen_log();
    sh_edit_key(&ed, 0x01);   // Ctrl-A: cursor home
    sh_edit_key(&ed, 'Z');    // insert at the start: full redraw
    CHECK(strstr(screen, "Zabcdefghijklmnopqrstuvwxyzabcdefgh") != NULL);
    CHECK(strlen(screen) > 300);
}

int main(void)
{
    test_typing_and_enter();
    test_cursor_and_delete();
    test_utf8_cursor();
    test_history();
    test_history_drops_oldest();
    test_ctrl_keys();
    test_ctrl_l();
    test_line_full();
    test_longest_line();
    test_completion();
    test_wrap_typing();
    test_wrap_left_right();
    test_wrap_exact_fill();
    test_wrap_home_end();
    test_wrap_history();
    test_wrap_backspace_across_rows();
    test_wrap_insert_in_middle();
    test_wrap_kill();
    test_wrap_enter_from_first_row();
    test_plain_echo();
    test_prompt_has_no_tail();
    test_enter_sends_only_newline();
    test_wrap_pending_left_right();
    test_wrap_enter_from_pending();
    test_wrap_default_width();
    test_wrap_utf8();
    test_one_write_per_key();
    test_long_line_comes_out_whole();
    start_editor(out);
    printf("RESULT: %s\n", failures ? "failed" : "ok");
    return failures > 0;
}
