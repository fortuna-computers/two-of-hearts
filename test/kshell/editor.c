/* The editor: its text and its keys. What it draws is in test/pc/kshell-editor.c. */
#include "editor.h"
#include "kernel.h"
#include "test.h"

static Editor e;

/* 20 columns, and 9 rows of text. */
static void open_text(const char *text)
{
    editor_close(&e);
    editor_open(&e, "notes.txt", heap_text(text), strlen(text), 20, 10);
}

static void press(KshellKey key, int times)
{
    while (times-- > 0)
        CHECK(editor_key(&e, key) == EDITOR_GOES_ON);
}

static void type(const char *text)
{
    for (; *text; text++)
        press((unsigned char)*text, 1);
}

static void put_cursor(size_t at)
{
    press(KEY_PAGE_UP, (int)e.lines);
    press(KEY_HOME, 1);
    while (e.cursor < at)
        press(KEY_RIGHT, 1);
}

static void check_text(const char *text, size_t cursor, int line)
{
    unsigned lines = 1, cursor_line = 1;

    for (size_t i = 0; text[i]; i++) {
        lines += text[i] == '\n';
        cursor_line += text[i] == '\n' && i < cursor;
    }
    test_check(e.size == strlen(text) && memcmp(e.text, text, e.size) == 0, __FILE__, line,
               "the right text");
    test_check(e.cursor == cursor, __FILE__, line, "the cursor in the right place");
    test_check(e.lines == lines && e.line == cursor_line, __FILE__, line, "the right line numbers");
}
#define TEXT(text, cursor) check_text(text, cursor, __LINE__)

/* This key, in this text, with the cursor there. */
static void check_key(const char *before, size_t at, KshellKey key, const char *after,
                      size_t cursor, int line)
{
    open_text(before);
    put_cursor(at);
    test_check(e.cursor == at && !e.changed, __FILE__, line, "the cursor where it is wanted");
    test_check(editor_key(&e, key) == EDITOR_GOES_ON, __FILE__, line, "nothing for the caller");
    check_text(after, cursor, line);
    test_check(e.changed == (strcmp(before, after) != 0), __FILE__, line, "changed is right");
}
#define KEY(before, at, key, after, cursor) check_key(before, at, key, after, cursor, __LINE__)
#define MOVE(text, at, key, cursor) check_key(text, at, key, text, cursor, __LINE__)

/* ---- Moving ---- */

static void test_moving(void)
{
    static const KshellKey all[] = { KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_UP, KEY_DOWN,
                                     KEY_PAGE_UP, KEY_PAGE_DOWN, KEY_BACKSPACE, KEY_DELETE,
                                     KEY_CTRL('K'), KEY_CTRL('U'), KEY_ESCAPE, KEY_CTRL('A'), 0x85 };

    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        MOVE("", 0, all[i], 0);

    MOVE("ab\ncd", 0, KEY_LEFT, 0);
    MOVE("ab\ncd", 1, KEY_LEFT, 0);
    MOVE("ab\ncd", 3, KEY_LEFT, 2);
    MOVE("ab\ncd", 2, KEY_RIGHT, 3);
    MOVE("ab\ncd", 5, KEY_RIGHT, 5);
    MOVE("ab\ncd", 4, KEY_HOME, 3);
    MOVE("ab\ncd", 3, KEY_HOME, 3);
    MOVE("ab\ncd", 0, KEY_END, 2);
    MOVE("ab\ncd", 2, KEY_END, 2);
    MOVE("ab\ncd", 3, KEY_END, 5);
    MOVE("ab\ncd", 1, KEY_UP, 1);
    MOVE("ab\ncd", 4, KEY_UP, 1);
    MOVE("ab\ncd", 1, KEY_DOWN, 4);
    MOVE("ab\ncd", 4, KEY_DOWN, 4);
    MOVE("ab\n", 2, KEY_DOWN, 3);

    /* 1 to 4 bytes */
    MOVE("a\u00e3\u20ac\U0001f600", 1, KEY_RIGHT, 3);
    MOVE("a\u00e3\u20ac\U0001f600", 3, KEY_RIGHT, 6);
    MOVE("a\u00e3\u20ac\U0001f600", 6, KEY_RIGHT, 10);
    MOVE("a\u00e3\u20ac\U0001f600", 10, KEY_LEFT, 6);
    MOVE("a\u00e3\u20ac\U0001f600", 6, KEY_LEFT, 3);
    MOVE("a\u00e3\u20ac\U0001f600", 3, KEY_LEFT, 1);
}

static void test_wanted_column(void)
{
    open_text("abcdef\nab\n\nabcdef\n\tx\n");
    put_cursor(5);
    press(KEY_DOWN, 1);
    CHECK(e.cursor == 9 && e.column == 2);
    press(KEY_DOWN, 1);
    CHECK(e.cursor == 10);
    press(KEY_DOWN, 1);
    CHECK(e.cursor == 16 && e.column == 5);
    press(KEY_DOWN, 1); /* a tab is 4 columns, then x */
    CHECK(e.cursor == 20 && e.column == 5);
    press(KEY_UP, 4);
    CHECK(e.cursor == 5);
    press(KEY_DOWN, 1);
    press(KEY_END, 1); /* the wanted one is now this */
    press(KEY_UP, 1);
    CHECK(e.cursor == 2);
    press(KEY_DOWN, 4); /* inside the tab */
    CHECK(e.cursor == 18 && e.column == 0);
    press(KEY_UP, 1);
    CHECK(e.cursor == 13);

    open_text("a\tb\tc");
    press(KEY_RIGHT, 2);
    CHECK(e.column == 4);
    press(KEY_RIGHT, 2);
    CHECK(e.column == 8);
}

/* "1\n2\n...": lines of 2 bytes up to the ninth. */
static void open_lines(unsigned count)
{
    static char text[400];
    int size = 0;

    for (unsigned i = 1; i <= count; i++)
        size += snprintf(text + size, sizeof text - (size_t)size, i < count ? "%u\n" : "%u", i);
    open_text(text);
}

static void test_pages(void)
{
    open_lines(40);
    CHECK(e.lines == 40 && e.top_line == 1);
    press(KEY_DOWN, 8);
    CHECK(e.line == 9 && e.top_line == 1);
    press(KEY_DOWN, 1);
    CHECK(e.line == 10 && e.top_line == 2 && e.top == 2);
    press(KEY_PAGE_DOWN, 1);
    CHECK(e.line == 19 && e.top_line == 11);
    press(KEY_PAGE_DOWN, 2);
    CHECK(e.line == 37 && e.top_line == 29);
    press(KEY_PAGE_DOWN, 1);
    CHECK(e.line == 40 && e.top_line == 32);
    press(KEY_PAGE_DOWN, 1);
    CHECK(e.line == 40 && e.top_line == 32);
    press(KEY_PAGE_UP, 1);
    CHECK(e.line == 31 && e.top_line == 23);
    press(KEY_PAGE_UP, 4);
    CHECK(e.line == 1 && e.top_line == 1 && e.top == 0);

    editor_go_to_line(&e, 30); /* far away: to the middle */
    CHECK(e.line == 30 && e.top_line == 26 && e.cursor == e.size - 32);
    editor_go_to_line(&e, 25);
    CHECK(e.top_line == 25);
    editor_go_to_line(&e, 1000);
    CHECK(e.line == 40 && e.top_line == 32);
    editor_go_to_line(&e, 0);
    CHECK(e.line == 1 && e.cursor == 0 && e.top_line == 1);

    /* The line at the top joins the one above it. */
    editor_go_to_line(&e, 40);
    press(KEY_UP, 8);
    CHECK(e.line == 32 && e.top_line == 32);
    press(KEY_BACKSPACE, 1);
    CHECK(e.line == 31 && e.top_line == 31 && e.lines == 39 && e.text[e.top - 1] == '\n');
}

/* 20 columns; the view moves by 6. */
static void test_left(void)
{
    open_text("0123456789012345678901234567890123456789\n01234567890123456789\n");
    press(KEY_RIGHT, 18);
    CHECK(e.left == 0);
    press(KEY_RIGHT, 1); /* under the ">" */
    CHECK(e.left == 6);
    press(KEY_END, 1);
    CHECK(e.column == 40 && e.left == 24);
    press(KEY_LEFT, 15);
    CHECK(e.column == 25 && e.left == 24);
    press(KEY_LEFT, 1); /* under the "<" */
    CHECK(e.column == 24 && e.left == 18);
    press(KEY_HOME, 1);
    CHECK(e.left == 0);
    press(KEY_DOWN, 1); /* as wide as the screen */
    press(KEY_RIGHT, 19);
    CHECK(e.left == 0);
    press(KEY_RIGHT, 1);
    CHECK(e.left == 6);
    press(KEY_DOWN, 1);
    CHECK(e.left == 0);
}

/* ---- Changing ---- */

static void test_changing(void)
{
    KEY("", 0, 'a', "a", 1);
    KEY("bc\nd", 0, 'a', "abc\nd", 1);
    KEY("bc\nd", 1, 0xe3, "b\u00e3c\nd", 3);
    KEY("bc\nd", 2, 0x20ac, "bc\u20ac\nd", 5);
    KEY("bc\nd", 3, 0x1f600, "bc\n\U0001f600d", 7);
    KEY("bc\nd", 4, KEY_TAB, "bc\nd\t", 5);
    KEY("", 0, KEY_ENTER, "\n", 1);
    KEY("bc\nd", 0, KEY_ENTER, "\nbc\nd", 1);
    KEY("bc\nd", 1, KEY_ENTER, "b\nc\nd", 2);
    KEY("bc\nd", 2, KEY_ENTER, "bc\n\nd", 3);
    KEY("bc\nd", 4, KEY_ENTER, "bc\nd\n", 5);

    KEY("ab\nc", 0, KEY_BACKSPACE, "ab\nc", 0);
    KEY("ab\nc", 1, KEY_BACKSPACE, "b\nc", 0);
    KEY("ab\nc", 3, KEY_BACKSPACE, "abc", 2);
    KEY("ab\nc", 4, KEY_BACKSPACE, "ab\n", 3);
    KEY("ab\nc", 0, KEY_DELETE, "b\nc", 0);
    KEY("ab\nc", 2, KEY_DELETE, "abc", 2);
    KEY("ab\nc", 4, KEY_DELETE, "ab\nc", 4);
    KEY("a\u00e3\u20ac\U0001f600", 10, KEY_BACKSPACE, "a\u00e3\u20ac", 6);
    KEY("a\u00e3\u20ac\U0001f600", 3, KEY_DELETE, "a\u00e3\U0001f600", 3);

    KEY("ab", 1, KEY_ESCAPE, "ab", 1);
    KEY("ab", 1, KEY_CTRL('A'), "ab", 1);
    KEY("ab", 1, 0x7f, "ab", 1);
    KEY("ab", 1, 0x9b, "ab", 1);
}

static void test_long_line_ends(void)
{
    MOVE("ab\r\ncd\r\n", 2, KEY_RIGHT, 4);
    MOVE("ab\r\ncd\r\n", 4, KEY_LEFT, 2);
    MOVE("ab\r\ncd\r\n", 0, KEY_END, 2);
    MOVE("ab\r\n\r\ncd", 2, KEY_DOWN, 4);
    MOVE("\r\n\r\n", 2, KEY_LEFT, 0);
    KEY("ab\r\ncd", 5, KEY_ENTER, "ab\r\nc\r\nd", 7);
    KEY("ab\ncd\r\n", 1, KEY_ENTER, "a\nb\ncd\r\n", 2); /* as in the first line */
    KEY("ab\r\ncd", 4, KEY_BACKSPACE, "abcd", 2);
    KEY("ab\r\ncd", 2, KEY_DELETE, "abcd", 2);
    KEY("ab\r\ncd", 2, 'x', "abx\r\ncd", 3);
    KEY("ab\r\ncd", 1, KEY_CTRL('K'), "cd", 0);

    /* A '\r' alone is a character, until a '\n' follows it. */
    MOVE("a\rb", 1, KEY_RIGHT, 2);
    KEY("a\rb\nc", 2, KEY_DELETE, "a\r\nc", 1);
    KEY("a\rb\nc", 3, KEY_BACKSPACE, "a\r\nc", 1);
}

static void test_cutting(void)
{
    open_text("1\n2\n3\n4");
    press(KEY_RIGHT, 3);
    press(KEY_CTRL('K'), 1);
    TEXT("1\n3\n4", 2);
    press(KEY_CTRL('U'), 2);
    TEXT("1\n2\n2\n3\n4", 6);

    open_text("1\n2\n3\n4\n5");
    press(KEY_DOWN, 1);
    press(KEY_CTRL('K'), 3);
    TEXT("1\n5", 2);
    press(KEY_END, 1);
    press(KEY_CTRL('U'), 1); /* before the cursor's line */
    TEXT("1\n2\n3\n4\n5", 8);
    press(KEY_CTRL('K'), 1); /* begins again */
    press(KEY_CTRL('K'), 1); /* there is nothing here */
    TEXT("1\n2\n3\n4\n", 8);
    press(KEY_CTRL('U'), 1);
    TEXT("1\n2\n3\n4\n5", 9);
    press(KEY_CTRL('U'), 1); /* its line needs an end now */
    TEXT("1\n2\n3\n4\n5\n5", 10);

    open_text("ab");
    press(KEY_CTRL('U'), 1); /* nothing was cut */
    CHECK(!e.changed);
    press(KEY_CTRL('K'), 1);
    TEXT("", 0);
    press(KEY_CTRL('U'), 1);
    TEXT("ab", 2);
    press(KEY_CTRL('U'), 1);
    TEXT("ab\nab", 3);
}

/* ---- Searching ---- */

static void search(const char *text)
{
    press(KEY_CTRL('F'), 1);
    press(KEY_CTRL('U'), 1); /* the last one */
    type(text);
    CHECK(e.mode == EDITOR_SEARCHING);
    press(KEY_ENTER, 1);
    CHECK(e.mode == EDITOR_TYPING);
}

static void test_search(void)
{
    open_lines(40);
    search("3");
    CHECK(e.cursor == 4 && e.line == 3 && !e.message[0]);
    press(KEY_CTRL('F'), 1);
    press(KEY_ENTER, 1);
    CHECK(e.line == 13 && e.column == 1 && e.top_line == 9);
    search("39");
    CHECK(e.line == 39);
    search("3");
    CHECK(e.line == 3 && strcmp(e.message, "found from the top") == 0);
}

static void test_search_around(void)
{
    open_text("one two\none two");
    search("one");
    CHECK(e.cursor == 8 && !e.message[0]);
    search("one");
    CHECK(e.cursor == 0 && strcmp(e.message, "found from the top") == 0);
    press(KEY_RIGHT, 1);
    CHECK(!e.message[0]);
    search("three");
    CHECK(e.cursor == 1 && strcmp(e.message, "not found") == 0);
    search("ONE");
    CHECK(e.cursor == 1 && e.message[0]);
    search("");
    CHECK(e.cursor == 1 && !e.message[0]);
    search("two\u00e3");
    CHECK(e.message[0]);
    search("one two");
    CHECK(e.cursor == 8);
    search("one two"); /* also the only one, at the cursor */
    search("two");
    CHECK(e.cursor == 4);
    press(KEY_CTRL('F'), 1);
    type("x");
    press(KEY_ESCAPE, 1);
    CHECK(e.mode == EDITOR_TYPING && e.cursor == 4 && !e.changed);

    open_text("");
    search("a");
    CHECK(e.cursor == 0 && strcmp(e.message, "not found") == 0);
    open_text("abab");
    search("ab");
    CHECK(e.cursor == 2);
    search("ab");
    CHECK(e.cursor == 0);
    press(KEY_CTRL('K'), 1);
    type("x");
    search("ab"); /* longer than the text */
    CHECK(strcmp(e.message, "not found") == 0);
}

/* ---- Saving, leaving, read only ---- */

static void test_leaving(void)
{
    open_text("ab");
    CHECK(editor_key(&e, KEY_CTRL('S')) == EDITOR_SAVE);
    CHECK(editor_key(&e, KEY_CTRL('Q')) == EDITOR_LEAVE);
    type("x");
    press(KEY_CTRL('Q'), 1);
    CHECK(e.mode == EDITOR_ASKING);
    press('z', 1);
    CHECK(e.mode == EDITOR_ASKING);
    press('n', 1);
    CHECK(e.mode == EDITOR_TYPING);
    press(KEY_CTRL('Q'), 1);
    press(KEY_ESCAPE, 1);
    CHECK(e.mode == EDITOR_TYPING);
    TEXT("xab", 1);
    press(KEY_CTRL('Q'), 1);
    CHECK(editor_key(&e, 'y') == EDITOR_LEAVE);

    e.mode = EDITOR_TYPING;
    e.changed = false; /* as after a save */
    CHECK(editor_key(&e, KEY_CTRL('Q')) == EDITOR_LEAVE);
}

static void test_read_only(void)
{
    static const KshellKey keys[] = { 'a', KEY_ENTER, KEY_TAB, KEY_BACKSPACE, KEY_DELETE,
                                      KEY_CTRL('K'), KEY_CTRL('U'), KEY_CTRL('S') };

    open_text("ab\ncd");
    e.read_only = true;
    press(KEY_RIGHT, 1);
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        press(keys[i], 1);
        CHECK(strcmp(e.message, "read only") == 0);
        press(KEY_ESCAPE, 1);
        CHECK(!e.message[0]);
    }
    TEXT("ab\ncd", 1);
    search("cd");
    CHECK(e.cursor == 3);
    CHECK(editor_key(&e, KEY_CTRL('Q')) == EDITOR_LEAVE);
}

/* ---- Limits ---- */

static bool refused(void)
{
    return strcmp(e.message, "no more fits") == 0;
}

static void test_longest(void)
{
    char *text = mem_alloc(EDITOR_LONGEST - 1);

    CHECK(text != NULL);
    if (!text)
        return;
    memset(text, 'a', EDITOR_LONGEST - 1);
    text[9] = '\n';
    editor_close(&e);
    editor_open(&e, "notes.txt", text, EDITOR_LONGEST - 1, 20, 10);
    press(0xe3, 1);
    CHECK(refused() && !e.changed && e.size == EDITOR_LONGEST - 1);
    press('b', 1);
    CHECK(!refused() && e.changed && e.size == EDITOR_LONGEST);
    press('b', 1);
    CHECK(refused() && e.size == EDITOR_LONGEST && e.cursor == 1);
    CHECK(e.text[0] == 'b' && e.text[1] == 'a' && e.text[10] == '\n');
    press(KEY_CTRL('K'), 1);
    press(KEY_CTRL('U'), 1);
    CHECK(!refused() && e.size == EDITOR_LONGEST && e.cursor == 11);
    press(KEY_CTRL('U'), 1);
    CHECK(refused() && e.size == EDITOR_LONGEST && e.cursor == 11 && e.lines == 2);
    press(KEY_BACKSPACE, 1);
    CHECK(e.size == EDITOR_LONGEST - 1 && e.lines == 1);
}

static void test_no_memory(void)
{
    open_text("ab\ncd");
    size_t free = mem_free_size();
    void *taken = free > MEMORY_KEPT_FREE ? mem_alloc(free - MEMORY_KEPT_FREE) : NULL;

    CHECK(taken != NULL);
    press('x', 1);
    CHECK(refused());
    press(KEY_CTRL('K'), 1);
    CHECK(refused());
    TEXT("ab\ncd", 0);
    CHECK(!e.changed);
    mem_free(taken);
    press('x', 1);
    TEXT("xab\ncd", 1);
}

/* ---- Many keys, compared with a simple model ---- */

/* One number for each character, line ends included. */
#define MODEL_SIZE 20000
typedef struct {
    KshellKey text[MODEL_SIZE], cut[MODEL_SIZE];
    size_t size, cursor, cut_size;
    unsigned wanted;
    bool cutting;
    char bytes[MODEL_SIZE * 4];
} Model;
static Model *m;

static size_t model_start(size_t at)
{
    while (at > 0 && m->text[at - 1] != '\n')
        at--;
    return at;
}

static size_t model_end(size_t at)
{
    while (at < m->size && m->text[at] != '\n')
        at++;
    return at;
}

static unsigned model_column(size_t at)
{
    unsigned column = 0;

    for (size_t i = model_start(at); i < at; i++)
        column = m->text[i] == '\t' ? (column / 4 + 1) * 4 : column + 1;
    return column;
}

static void model_insert(const KshellKey *keys, size_t count)
{
    memmove(m->text + m->cursor + count, m->text + m->cursor,
            (m->size - m->cursor) * sizeof *keys);
    memcpy(m->text + m->cursor, keys, count * sizeof *keys);
    m->size += count;
    m->cursor += count;
}

static void model_remove(size_t from, size_t to)
{
    memmove(m->text + from, m->text + to, (m->size - to) * sizeof *m->text);
    m->size -= to - from;
    m->cursor = from;
}

/* One line up or down, to the last place that isn't after the wanted column. */
static void model_line(bool down)
{
    size_t at = down ? model_end(m->cursor) + 1 : model_start(m->cursor);

    if (down ? at > m->size : at == 0)
        return;
    size_t start = down ? at : model_start(at - 1);
    for (at = model_end(start); model_column(at) > m->wanted; at--)
        ;
    m->cursor = at;
}

static void model_cut(void)
{
    size_t from = model_start(m->cursor), to = model_end(m->cursor);

    if (to < m->size)
        to++;
    if (from == to)
        return;
    if (!m->cutting)
        m->cut_size = 0;
    memcpy(m->cut + m->cut_size, m->text + from, (to - from) * sizeof *m->text);
    m->cut_size += to - from;
    m->cutting = true;
    model_remove(from, to);
}

static void model_paste(void)
{
    static const KshellKey line_end = '\n';

    if (m->cut_size == 0)
        return;
    m->cursor = model_start(m->cursor);
    bool last = m->cursor == m->size;
    model_insert(m->cut, m->cut_size);
    if (!last && m->cut[m->cut_size - 1] != '\n')
        model_insert(&line_end, 1);
}

static void model_key(KshellKey key, unsigned page)
{
    static const KshellKey tab = '\t', line_end = '\n';
    bool vertical = false;

    if (key != KEY_CTRL('K'))
        m->cutting = false;
    switch (key) {
    case KEY_LEFT: m->cursor -= m->cursor > 0; break;
    case KEY_RIGHT: m->cursor += m->cursor < m->size; break;
    case KEY_HOME: m->cursor = model_start(m->cursor); break;
    case KEY_END: m->cursor = model_end(m->cursor); break;
    case KEY_TAB: model_insert(&tab, 1); break;
    case KEY_ENTER: model_insert(&line_end, 1); break;
    case KEY_BACKSPACE:
        if (m->cursor > 0)
            model_remove(m->cursor - 1, m->cursor);
        break;
    case KEY_DELETE:
        if (m->cursor < m->size)
            model_remove(m->cursor, m->cursor + 1);
        break;
    case KEY_CTRL('K'): model_cut(); break;
    case KEY_CTRL('U'): model_paste(); break;
    case KEY_ESCAPE: break;
    case KEY_UP:
    case KEY_DOWN:
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        vertical = true;
        for (unsigned i = key == KEY_UP || key == KEY_DOWN ? 1 : page; i > 0; i--)
            model_line(key == KEY_DOWN || key == KEY_PAGE_DOWN);
        break;
    default: model_insert(&key, 1);
    }
    if (!vertical)
        m->wanted = model_column(m->cursor);
}

static bool same_as_model(bool long_ends)
{
    size_t size = 0, cursor = 0;
    unsigned lines = 1, line = 1;

    for (size_t i = 0; i <= m->size; i++) {
        if (i == m->cursor) {
            cursor = size;
            line = lines;
        }
        if (i == m->size)
            break;
        if (m->text[i] == '\n') {
            lines++;
            if (long_ends)
                m->bytes[size++] = '\r';
        }
        size += utf8_encode(m->text[i], m->bytes + size);
    }
    return e.size == size && memcmp(e.text, m->bytes, size) == 0 && e.cursor == cursor &&
           e.line == line && e.lines == lines && e.column == model_column(m->cursor);
}

static bool cursor_shows(void)
{
    return e.line >= e.top_line && e.line < e.top_line + e.rows - 1 && e.column >= e.left &&
           e.column < e.left + e.columns && (e.top == 0 || e.text[e.top - 1] == '\n');
}

static void test_random_keys(bool long_ends)
{
    static const KshellKey line_end = '\n';
    bool same = true, shows = true;

    *m = (Model){ .size = 0 };
    model_insert(&line_end, 1); /* the first line says which ends the others get */
    m->cursor = 0;
    open_text(long_ends ? "\r\n" : "\n");
    for (int i = 0; i < 5000 && same && shows; i++) {
        KshellKey key = random_key();

        if (m->size + m->cut_size + 2 > MODEL_SIZE / 2)
            key = KEY_CTRL('K');
        /* Without a first line that has an end, the next ones would be short. */
        if (long_ends && m->cursor <= model_end(0) + 1 &&
            (key == KEY_CTRL('K') || key == KEY_BACKSPACE || key == KEY_DELETE))
            key = 'd';
        press(key, 1);
        model_key(key, e.rows - 1);
        same = same_as_model(long_ends);
        shows = cursor_shows();
    }
    CHECK(same);
    CHECK(shows);
}

/* ---- */

void kernel_main(void)
{
    size_t free = mem_free_size();

    test_moving();
    test_wanted_column();
    test_pages();
    test_left();
    test_changing();
    test_long_line_ends();
    test_cutting();
    test_search();
    test_search_around();
    test_leaving();
    test_read_only();
    test_longest();
    test_no_memory();
    m = mem_alloc(sizeof *m);
    CHECK(m != NULL);
    if (m) {
        test_random_keys(false);
        test_random_keys(true);
    }
    mem_free(m);
    editor_close(&e);
    CHECK(mem_free_size() >= free);
    test_end();
}
