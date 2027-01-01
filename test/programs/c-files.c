/* The files of stdio.h, from core.1. The first argument is a letter that says what to do. Ends with 0, or with the line of
 * what was wrong. The file must be /tmp/c-files.prog, which it starts again. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdio_ext.h>
#include <stdlib.h>

#include "c-children.h"

#define ITSELF "/tmp/c-files.prog"
#define PATH "/tmp/c-file"

#define FAILS(call, with) (errno = 0, (call) != 0 && errno == (with))
#define NO_FILE(call, with) (errno = 0, (call) == NULL && errno == (with))

/* ---- Opening, reading and writing ---- */

static bool has_text(FILE *f, const char *text)
{
    char now[64];
    size_t got = fread(now, 1, sizeof now, f);

    return got == strlen(text) && memcmp(now, text, got) == 0 && feof(f) && !ferror(f);
}

static bool write_closed(const char *mode, const char *text)
{
    FILE *f = fopen(PATH, mode);

    return f && fputs(text, f) >= 0 && fclose(f) == 0;
}

static int modes(void)
{
    FILE *f;

    NEED(NO_FILE(fopen(PATH, "r"), ENOENT) && NO_FILE(fopen(PATH, "r+"), ENOENT));
    NEED(NO_FILE(fopen(PATH, "q"), EINVAL) && NO_FILE(fopen("/tmp", "r"), EISDIR));
    NEED(NO_FILE(fopen("/tmp", "w"), EISDIR) && NO_FILE(fopen("", "r"), ENOENT));

    NEED(write_closed("wx", "first") && NO_FILE(fopen(PATH, "wx"), EEXIST) && file_is(PATH, "first"));
    NEED(write_closed("w", "new") && file_is(PATH, "new") && write_closed("ab", "+a") && file_is(PATH, "new+a"));
    NEED(write_closed("r+", "NE") && file_is(PATH, "NEw+a"));

    f = fopen(PATH, "rb");
    NEED(f && has_text(f, "NEw+a") && fputc('x', f) == EOF && ferror(f));
    clearerr(f);
    NEED(!ferror(f) && !feof(f) && fgetc(f) == EOF && feof(f) && fclose(f) == 0);

    f = fopen(PATH, "w+");
    NEED(f && file_is(PATH, "") && fputs("abc", f) >= 0);
    rewind(f);
    NEED(has_text(f, "abc") && fclose(f) == 0);

    f = fopen(PATH, "a");
    NEED(f && fgetc(f) == EOF && ferror(f) && fclose(f) == 0);
    f = fopen(PATH, "a+");
    NEED(f && fgetc(f) == 'a' && fseek(f, 0, SEEK_SET) == 0 && fputc('d', f) == 'd' && ftell(f) == 4);
    NEED(fseek(f, 1, SEEK_SET) == 0 && has_text(f, "bcd") && fclose(f) == 0);

    f = fopen(PATH, "wx+");
    NEED(!f && remove(PATH) == 0 && (f = fopen(PATH, "w+x")) && fclose(f) == 0);
    NEED(remove(PATH) == 0);
    return 0;
}

static int moves(void)
{
    FILE *f = fopen(PATH, "w+");
    fpos_t place;
    char text[16];

    NEED(f && fputs("0123456789", f) >= 0 && ftell(f) == 10);
    NEED(fseek(f, 3, SEEK_SET) == 0 && fgetc(f) == '3' && ftell(f) == 4);
    NEED(fseek(f, 2, SEEK_CUR) == 0 && fgetc(f) == '6' && fseek(f, -1, SEEK_END) == 0 && fgetc(f) == '9');
    NEED(fgetc(f) == EOF && feof(f) && fseek(f, 0, SEEK_CUR) == 0 && !feof(f));

    /* Reading, then writing in the same place, then reading. */
    NEED(fseek(f, 5, SEEK_SET) == 0 && fgetc(f) == '5' && fseek(f, 0, SEEK_CUR) == 0 && fputs("AB", f) >= 0);
    NEED(fflush(f) == 0 && file_is(PATH, "012345AB89") && fseek(f, 0, SEEK_CUR) == 0 && fgetc(f) == '8');

    NEED(fseek(f, 1, SEEK_SET) == 0 && fgetpos(f, &place) == 0 && fseek(f, 7, SEEK_SET) == 0);
    NEED(fsetpos(f, &place) == 0 && fgetc(f) == '1');

    /* ungetc, also before the start of what was read, and over the end. */
    NEED(ungetc('x', f) == 'x' && ungetc('y', f) == 'y' && ungetc(EOF, f) == EOF);
    NEED(fgetc(f) == 'y' && fgetc(f) == 'x' && fgetc(f) == '2');
    NEED(fseek(f, 0, SEEK_END) == 0 && fgetc(f) == EOF && ungetc('z', f) == 'z' && !feof(f) && fgetc(f) == 'z');
    NEED(ungetc('w', f) == 'w' && fseek(f, 0, SEEK_SET) == 0 && fgetc(f) == '0');

    NEED(FAILS(fseek(f, -1, SEEK_SET), EINVAL) && FAILS(fseek(f, 0, 7), EINVAL) && fgetc(f) == '1');
    NEED(fseek(f, 12, SEEK_SET) == 0 && fgetc(f) == EOF && fseek(f, 12, SEEK_SET) == 0 && fputc('!', f) == '!');
    NEED(fseek(f, 9, SEEK_SET) == 0 && fread(text, 1, 16, f) == 4 && memcmp(text, "9\0\0!", 4) == 0);

    /* Over 4 GB, where nothing is written. */
    NEED(fseeko(f, 5000000000, SEEK_SET) == 0 && ftello(f) == 5000000000 && fgetc(f) == EOF);
#if LONG_MAX < 5000000000
    NEED(FAILS(ftell(f), EOVERFLOW));
#endif
    NEED(fclose(f) == 0 && remove(PATH) == 0);

    f = fopen("/dev/null", "r");
    NEED(f && FAILS(fseek(f, 0, SEEK_CUR), ESPIPE) && ftell(f) == -1 && fclose(f) == 0);
    return 0;
}

static int lines(void)
{
    enum { LONG = 3000 };
    static char line[LONG + 10];
    char *text = NULL;
    size_t size = 0, length;
    FILE *f = fopen(PATH, "w+");

    NEED(f);
    for (int i = 0; i < LONG; i++)
        NEED(fputc('a' + i % 26, f) != EOF);
    NEED(fputs("\n\nlast", f) >= 0);

    rewind(f);
    NEED(fgets(line, sizeof line, f) == line && strlen(line) == LONG + 1 && line[LONG] == '\n');
    for (int i = 0; i < LONG; i++)
        NEED(line[i] == 'a' + i % 26);
    NEED(fgets(line, sizeof line, f) && strcmp(line, "\n") == 0);
    NEED(fgets(line, 3, f) && strcmp(line, "la") == 0 && fgets(line, 9, f) && strcmp(line, "st") == 0);
    NEED(!fgets(line, 9, f) && feof(f) && !ferror(f));

    rewind(f);
    NEED(getline(&text, &size, f) == LONG + 1 && size > LONG + 1 && text[LONG - 1] == 'a' + (LONG - 1) % 26);
    NEED(getline(&text, &size, f) == 1 && getline(&text, &size, f) == 4 && strcmp(text, "last") == 0);
    NEED(getline(&text, &size, f) == -1 && feof(f));
    rewind(f);
    NEED(getdelim(&text, &size, 'c', f) == 3 && strcmp(text, "abc") == 0);
    NEED(fgetln(f, &length) && length == LONG - 3 + 1);
    free(text);

    /* Parts of any size: the same bytes. */
    static char whole[LONG + 6], parts[LONG + 6];
    rewind(f);
    NEED(fread(whole, 1, sizeof whole, f) == sizeof whole);
    for (size_t part = 1; part < 2600; part = part * 2 + 1) {
        size_t at = 0, got;

        rewind(f);
        while ((got = fread(parts + at, 1, part < sizeof parts - at ? part : sizeof parts - at, f)) > 0)
            at += got;
        NEED(at == sizeof parts && memcmp(whole, parts, at) == 0);
        rewind(f);
        for (at = 0; at < sizeof parts; at += got) {
            got = part < sizeof parts - at ? part : sizeof parts - at;
            NEED(fwrite(whole + at, 1, got, f) == got);
        }
    }
    rewind(f);
    NEED(fread(parts, 1, sizeof parts, f) == sizeof parts && memcmp(whole, parts, sizeof parts) == 0);
    NEED(fread(parts, 0, 5, f) == 0 && fwrite(parts, 5, 0, f) == 0);
    NEED(putw(123456, f) == 0 && fseek(f, -(long)sizeof(int), SEEK_CUR) == 0 && getw(f) == 123456);
    NEED(fclose(f) == 0 && remove(PATH) == 0);
    return 0;
}

static int buffers(void)
{
    char own[64];
    FILE *f = fopen(PATH, "w");

    NEED(f && fputs("line\n", f) >= 0 && file_is(PATH, "") && __fpending(f) == 5 && fflush(f) == 0);
    NEED(file_is(PATH, "line\n") && fclose(f) == 0);

    f = fopen(PATH, "w");
    NEED(f && setvbuf(f, NULL, _IONBF, 0) == 0 && fputc('a', f) == 'a' && file_is(PATH, "a"));
    NEED(fputs("bc", f) >= 0 && file_is(PATH, "abc") && fclose(f) == 0);

    f = fopen(PATH, "w");
    NEED(f && setvbuf(f, NULL, _IOLBF, 0) == 0 && fputs("one\ntwo", f) >= 0 && file_is(PATH, "one\n"));
    NEED(fputc('\n', f) == '\n' && file_is(PATH, "one\ntwo\n") && fclose(f) == 0);

    f = fopen(PATH, "w");
    NEED(f && setvbuf(f, own, _IOFBF, sizeof own) == 0 && __fbufsize(f) < sizeof own);
    for (int i = 0; i < 100; i++)
        NEED(fputc('0' + i % 10, f) != EOF);
    NEED(fclose(f) == 0 && setvbuf(stdout, NULL, 9, 0) != 0);
    f = fopen(PATH, "r");
    NEED(f && setvbuf(f, NULL, _IONBF, 0) == 0);
    for (int i = 0; i < 100; i++)
        NEED(fgetc(f) == '0' + i % 10);
    NEED(fgetc(f) == EOF && fclose(f) == 0);

    /* All of them, and those that are read keep their place. */
    FILE *a = fopen(PATH, "w"), *b = fopen(PATH "2", "w");
    NEED(a && b && fputs("a", a) >= 0 && fputs("b", b) >= 0 && fflush(NULL) == 0);
    NEED(file_is(PATH, "a") && file_is(PATH "2", "b") && fclose(a) == 0 && fclose(b) == 0);
    NEED(remove(PATH) == 0 && remove(PATH "2") == 0);
    return 0;
}

/* The kernel's test left no room in /tmp for more. */
static int full(void)
{
    static char buffer[20000];
    FILE *f = fopen("/tmp/full", "r+");

    NEED(f && setvbuf(f, buffer, _IOFBF, sizeof buffer) == 0);
    for (int i = 0; i < 15000; i++)
        NEED(fputc('x', f) == 'x');
    NEED(FAILS(fclose(f), ENOSPC));
    return 0;
}

/* ---- Two programs ---- */

static int append_child(void)
{
    return write_closed("a", "two") ? 0 : __LINE__;
}

static int append(void)
{
    FILE *f = fopen(PATH, "a");
    int child;

    NEED(f && fputs("one", f) >= 0 && fflush(f) == 0 && start_child(ITSELF, "A", NULL, NULL, NULL, &child));
    NEED_WORKS(end_of(child));
    NEED(fputs("three", f) >= 0 && fclose(f) == 0 && file_is(PATH, "onetwothree") && remove(PATH) == 0);
    return 0;
}

/* ---- Names ---- */

static int paths(void)
{
    FILE *f;

    NEED(b2h_folder_create("/tmp/folder") == OK && b2h_program_set_folder("/tmp/folder") == OK);
    NEED((f = fopen("short", "w")) && fclose(f) == 0 && is_there("/tmp/folder/short"));
    NEED((f = fopen("../folder/./short", "r")) && fclose(f) == 0);
    NEED(rename("short", "../moved") == 0 && is_there("/tmp/moved") && !is_there("/tmp/folder/short"));
    NEED(b2h_program_set_folder("/tmp") == OK && (f = fopen("moved", "r")) && fclose(f) == 0);
    NEED(remove("moved") == 0 && remove("folder") == 0 && !is_there("/tmp/folder"));
    return 0;
}

static int removing(void)
{
    char text[8] = "";
    FILE *f;

    NEED(FAILS(remove("/tmp/none"), ENOENT) && FAILS(remove("/tmp/no/file"), ENOENT) && FAILS(remove(""), ENOENT));
    NEED(FAILS(remove("/rom/bin"), EACCES) || errno == ENOENT);
    NEED(b2h_folder_create("/tmp/folder") == OK && make_file("/tmp/folder/a", "a"));
    NEED(FAILS(remove("/tmp/folder"), ENOTEMPTY) && FAILS(remove("/tmp/folder/a/b"), ENOTDIR));

    /* A link itself, also one that leads nowhere. */
    NEED(b2h_link_create("/tmp/link", "/tmp/folder/a") == OK && remove("/tmp/link") == 0);
    NEED(!is_there("/tmp/link") && is_there("/tmp/folder/a"));
    NEED(b2h_link_create("/tmp/link", "/tmp/none") == OK && remove("/tmp/link") == 0);

    /* The mark doesn't keep it, but comes back if something else does. */
    NEED(set_read_only("/tmp/folder", "a/read_only", true) && remove("/tmp/folder/a") == 0);
    NEED(make_file("/tmp/folder/a", "a") && set_read_only("/tmp", "folder/read_only", true));
    NEED(FAILS(remove("/tmp/folder"), ENOTEMPTY));
    B2hFileInfo info;
    NEED(b2h_file_info("/tmp/folder", &info) == OK && info.read_only);

    /* While it is open. */
    NEED((f = fopen("/tmp/folder/a", "r+")) && remove("/tmp/folder/a") == 0 && !is_there("/tmp/folder/a"));
    NEED(fgetc(f) == 'a' && fseek(f, 0, SEEK_SET) == 0 && fputs("bc", f) >= 0 && fseek(f, 0, SEEK_SET) == 0);
    NEED(fread(text, 1, 8, f) == 2 && strcmp(text, "bc") == 0 && fclose(f) == 0);
    NEED(remove("/tmp/folder") == 0 && !is_there("/tmp/folder"));
    return 0;
}

static int renaming(void)
{
    FILE *f;

    NEED(FAILS(rename("/tmp/none", "/tmp/b"), ENOENT) && FAILS(rename("/tmp/none", "/tmp/none"), ENOENT));
    NEED(make_file("/tmp/a", "a") && FAILS(rename("/tmp/a", "/tmp/no/b"), ENOENT));
    NEED(FAILS(rename("/tmp/a", ""), ENOENT) && is_there("/tmp/a"));
    NEED(rename("/tmp/a", "/tmp/a") == 0 && file_is("/tmp/a", "a"));
    NEED(rename("/tmp/a", "/tmp/b") == 0 && !is_there("/tmp/a") && file_is("/tmp/b", "a"));

    /* Onto a file: marked, and open. */
    NEED(make_file("/tmp/a", "new") && set_read_only("/tmp", "b/read_only", true) && (f = fopen("/tmp/b", "r")));
    NEED(rename("/tmp/a", "/tmp/b") == 0 && file_is("/tmp/b", "new") && !is_there("/tmp/a"));
    NEED(has_text(f, "a") && fclose(f) == 0);
    NEED((f = fopen("/tmp/b", "r+")) && rename("/tmp/b", "/tmp/a") == 0 && fputs("N", f) >= 0 && fclose(f) == 0);
    NEED(file_is("/tmp/a", "New"));

    /* The same file, through a link to its folder; and a link is not what it leads to. */
    NEED(b2h_link_create("/tmp/itself", "/tmp") == OK && rename("/tmp/a", "/tmp/itself/a") == 0);
    NEED(file_is("/tmp/a", "New") && remove("/tmp/itself") == 0 && b2h_link_create("/tmp/link", "/tmp/a") == OK);
    NEED(rename("/tmp/link", "/tmp/a") == 0 && !is_there("/tmp/link"));
    B2hFileInfo info;
    NEED(b2h_file_info("/tmp/a", &info) == OK && info.type == B2H_LINK && remove("/tmp/a") == 0);

    /* Folders. */
    NEED(b2h_folder_create("/tmp/one") == OK && b2h_folder_create("/tmp/two") == OK && make_file("/tmp/a", "a"));
    NEED(FAILS(rename("/tmp/a", "/tmp/one"), EISDIR) && FAILS(rename("/tmp/one", "/tmp/a"), ENOTDIR));
    NEED(FAILS(rename("/tmp/one", "/tmp/one/in"), EINVAL) && rename("/tmp/a", "/tmp/one/a") == 0);
    NEED(rename("/tmp/one", "/tmp/two") == 0 && file_is("/tmp/two/a", "a") && b2h_folder_create("/tmp/one") == OK);
    NEED(FAILS(rename("/tmp/one", "/tmp/two"), ENOTEMPTY) && FAILS(rename("/tmp/two/a/x", "/tmp/y"), ENOTDIR));

    /* A file with values isn't a folder. */
    NEED(make_file("/tmp/v.toml", "a = 1\n") && FAILS(rename("/tmp/v.toml/a", "/tmp/v.toml/b"), ENOTDIR));
    NEED(FAILS(rename("/tmp/one", "/tmp/v.toml/b"), ENOTDIR) && file_is("/tmp/v.toml", "a = 1\n"));
    NEED(FAILS(rename("/tmp/one", "/shared/one"), EXDEV) && is_there("/tmp/one"));
    NEED(remove("/tmp/v.toml") == 0 && remove("/tmp/one") == 0 && remove("/tmp/two/a") == 0 && remove("/tmp/two") == 0);
    return 0;
}

/* With a card. */
static int devices(void)
{
    FILE *f = fopen("/sd/file", "w");

    NEED(f && fputs("on the card", f) >= 0 && fclose(f) == 0 && file_is("/sd/file", "on the card"));
    NEED(FAILS(rename("/sd/file", "/tmp/file"), EXDEV) && is_there("/sd/file") && !is_there("/tmp/file"));
    NEED(make_file("/tmp/file", "here") && FAILS(rename("/tmp/file", "/sd/file"), EXDEV));
    NEED(file_is("/sd/file", "on the card") && file_is("/tmp/file", "here") && remove("/tmp/file") == 0);

    NEED(make_file("/sd/new", "new") && set_read_only("/sd", "file/read_only", true));
    NEED(rename("/sd/new", "/sd/file") == 0 && file_is("/sd/file", "new") && !is_there("/sd/new"));
    NEED(rename("/sd/FILE", "/sd/file") == 0 && file_is("/sd/file", "new"));
    NEED(set_read_only("/sd", "file/read_only", true) && remove("/sd/file") == 0 && !is_there("/sd/file"));
    return 0;
}

static int count_names(const char *folder)
{
    B2hFileInfo item;
    B2hFolder *open;
    int count = 0;

    if (b2h_folder_open(folder, &open) != OK)
        return -1;
    while (b2h_folder_next(open, &item) == OK)
        count++;
    b2h_folder_close(open);
    return count;
}

static int temporary(void)
{
    char name[L_tmpnam], *other;
    int before = count_names("/tmp");
    FILE *f = tmpfile(), *g = tmpfile();

    NEED(before > 0 && f && g && count_names("/tmp") == before);
    NEED(fputs("kept", f) >= 0 && fseek(f, 0, SEEK_SET) == 0 && has_text(f, "kept") && fgetc(g) == EOF);
    NEED(fclose(f) == 0 && fclose(g) == 0);

    NEED(tmpnam(name) == name && strncmp(name, "/tmp/", 5) == 0 && !is_there(name));
    NEED(tmpnam(NULL) && strcmp(tmpnam(NULL), name) != 0);
    NEED((other = tempnam(NULL, "abc")) && strncmp(other, "/tmp/abc_", 9) == 0 && !is_there(other));
    free(other);
    NEED((other = tempnam("/sd", NULL)) && strncmp(other, "/sd/temp_", 9) == 0);
    free(other);
    return 0;
}

/* ---- The program's output ---- */

static void write_last(void)
{
    fputs("last", stdout);
}

static int output_child(void)
{
    NEED(atexit(write_last) == 0 && putchar('l') == 'l' && puts("ine") >= 0 && getchar() == '1');
    NEED(fputs("half", stdout) >= 0 && fputs("err", stderr) >= 0 && getchar() == '2');
    NEED(fflush(stdout) == 0 && send(b2h_program_output(), " direct ") && fputs("rest ", stdout) >= 0);
    NEED(getchar() == EOF && feof(stdin));
    return 0;
}

static int closed_output_child(void)
{
    NEED(fputs("bye", stdout) >= 0 && fclose(stdout) == 0 && getchar() == EOF);
    return 0;
}

static int output(void)
{
    Stream *input, *to, *write_out, *from, *write_error, *from_error;
    int child;

    NEED(b2h_pipe_create(&input, &to) == OK && b2h_pipe_create(&from, &write_out) == OK);
    NEED(b2h_pipe_create(&from_error, &write_error) == OK);
    NEED(start_child(ITSELF, "O", input, write_out, write_error, &child));
    NEED(res2h_stream_close(write_out) == OK && res2h_stream_close(write_error) == OK);
    NEED(comes(from, "line\n") && comes_nothing(from) && send(to, "1"));
    NEED(comes(from_error, "err") && comes_nothing(from) && send(to, "2") && comes(from, "half direct "));
    NEED(comes_nothing(from) && res2h_stream_close(to) == OK && comes(from, "rest last") && comes_end(from));
    NEED_WORKS(end_of(child));
    NEED(res2h_stream_close(from) == OK && res2h_stream_close(from_error) == OK && res2h_stream_close(input) == OK);

    NEED(b2h_pipe_create(&input, &to) == OK && b2h_pipe_create(&from, &write_out) == OK);
    NEED(start_child(ITSELF, "C", input, write_out, NULL, &child) && res2h_stream_close(write_out) == OK);
    NEED(comes(from, "bye") && comes_end(from) && res2h_stream_close(to) == OK);
    NEED_WORKS(end_of(child));
    NEED(res2h_stream_close(from) == OK && res2h_stream_close(input) == OK);
    return 0;
}

static int file_output_child(void)
{
    /* The first line finds out that it is a file. */
    NEED(puts("one") >= 0 && puts("two") >= 0 && file_is(PATH, "one\n"));
    return 0;
}

static int file_output(void)
{
    Stream *file;
    int child;

    NEED(res2h_stream_open(PATH, OPEN_WRITE | OPEN_CREATE, &file, 0) == OK);
    NEED(start_child(ITSELF, "L", NULL, file, NULL, &child) && res2h_stream_close(file) == OK);
    NEED_WORKS(end_of(child));
    NEED(file_is(PATH, "one\ntwo\n") && remove(PATH) == 0);
    NEED(puts("nobody reads this") >= 0 && fflush(stdout) == 0 && getchar() == EOF && feof(stdin));
    return 0;
}

/* ---- In another way ---- */

static int reopening(void)
{
    FILE *f;

    NEED(make_file(PATH, "abc") && (f = fopen(PATH, "r")) && freopen(PATH "2", "w", f) == f);
    NEED(fputs("other", f) >= 0 && fclose(f) == 0 && file_is(PATH "2", "other") && file_is(PATH, "abc"));

    NEED(fputs("to nobody", stdout) >= 0 && freopen(PATH, "w", stdout) == stdout && fileno(stdout) == 1);
    NEED(puts("line") >= 0 && file_is(PATH, "") && fflush(stdout) == 0 && file_is(PATH, "line\n"));
    NEED(freopen("/dev/null", "w", stdout) == stdout && puts("gone") >= 0);

    /* Without a name: what the number allows. */
    NEED((f = fopen(PATH, "r+")) && freopen(NULL, "r", f) == f && fgetc(f) == 'l' && fputc('x', f) == EOF);
    NEED(fclose(f) == 0 && (f = fopen(PATH, "r")) && NO_FILE(freopen(NULL, "w", f), EBADF));
    NEED((f = fopen(PATH, "r")) && NO_FILE(freopen("/tmp/none", "r", f), ENOENT));
    NEED((f = fopen(PATH, "r+")) && freopen(NULL, "a", f) == f && fputs("end", f) >= 0 && fclose(f) == 0);
    NEED(file_is(PATH, "line\nend"));

    /* fdopen, of a number that wasn't opened to append. */
    NEED((f = fopen(PATH, "r+")) && fileno(f) == 3);
    FILE *same = fdopen(fileno(f), "a");
    NEED(same && fputs("!", same) >= 0 && fflush(same) == 0 && file_is(PATH, "line\nend!") && fclose(same) == 0);
    NEED(NO_FILE(fdopen(0, "q"), EINVAL) && fclose(f) == EOF); /* its number is closed */
    NEED(remove(PATH) == 0 && remove(PATH "2") == 0);
    return 0;
}

/* ---- In memory ---- */

typedef struct {
    char text[32];
    size_t size, at;
    bool closed;
} Cookie;

static ssize_t cookie_read(void *data, char *to, size_t size)
{
    Cookie *c = data;
    size_t got = size < c->size - c->at ? size : c->size - c->at;

    memcpy(to, c->text + c->at, got);
    c->at += got;
    return (ssize_t)got;
}

static ssize_t cookie_write(void *data, const char *from, size_t size)
{
    Cookie *c = data;

    memcpy(c->text + c->size, from, size);
    c->size += size;
    return (ssize_t)size;
}

static int cookie_close(void *data)
{
    ((Cookie *)data)->closed = true;
    return 0;
}

static int in_memory(void)
{
    char text[16] = "some text", *grown = NULL;
    size_t size = 0;
    FILE *f = fmemopen(text, 9, "r+");

    NEED(f && fgetc(f) == 's' && fseek(f, 5, SEEK_SET) == 0 && fputs("TEXT", f) >= 0 && fflush(f) == 0);
    NEED(strcmp(text, "some TEXT") == 0 && FAILS(fileno(f) < 0, EBADF) && fclose(f) == 0);

    f = open_memstream(&grown, &size);
    NEED(f);
    for (int i = 0; i < 5000; i++)
        NEED(fputc('0' + i % 10, f) != EOF);
    NEED(fclose(f) == 0 && size == 5000 && strlen(grown) == 5000 && grown[4999] == '9');
    free(grown);

    Cookie cookie = { "begin ", 6, 0, false };
    f = fopencookie(&cookie, "r+", (cookie_io_functions_t){ cookie_read, cookie_write, NULL, cookie_close });
    NEED(f && fgetc(f) == 'b' && fputs("end", f) >= 0 && fflush(f) == 0 && strcmp(cookie.text, "begin end") == 0);
    NEED(FAILS(fseek(f, 0, SEEK_SET), ENOTSUP) && fclose(f) == 0 && cookie.closed);
    return 0;
}

/* ---- Threads ---- */

#define THREADS 4
#define LINES 200

typedef struct {
    FILE *f;
    char letter;
    bool parts; /* each line in two parts, and a lock around them */
    bool worked;
} Writer;

static void write_lines(void *data)
{
    Writer *w = data;
    char half[21];

    memset(half, w->letter, 20);
    half[20] = '\0';
    w->worked = true;
    for (int i = 0; i < LINES; i++) {
        if (w->parts) {
            flockfile(w->f);
            w->worked &= fputs(half, w->f) >= 0 && ftrylockfile(w->f) == 0;
            if (i % 50 == 0)
                res2h_wait(NULL, 0, 1);
            funlockfile(w->f);
            w->worked &= fputs(half, w->f) >= 0 && putc_unlocked('\n', w->f) == '\n';
            funlockfile(w->f);
        } else {
            char line[42];

            strcpy(stpcpy(stpcpy(line, half), half), "\n");
            w->worked &= fputs(line, w->f) >= 0;
        }
    }
}

static int whole_lines(bool parts)
{
    FILE *f = fopen(PATH, "w+");
    Writer writers[THREADS];
    int threads[THREADS], count[THREADS] = { 0 };
    char line[64];

    NEED(f);
    for (int i = 0; i < THREADS; i++) {
        writers[i] = (Writer){ f, (char)('a' + i), parts, false };
        NEED(b2h_thread_start(write_lines, &writers[i], &threads[i]) == OK);
    }
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_wait(threads[i], SOON) == OK && writers[i].worked);
    rewind(f);
    while (fgets(line, sizeof line, f)) {
        NEED(strlen(line) == 41 && line[0] >= 'a' && line[0] < 'a' + THREADS);
        for (int i = 1; i < 40; i++)
            NEED(line[i] == line[0]);
        count[line[0] - 'a']++;
    }
    for (int i = 0; i < THREADS; i++)
        NEED(count[i] == LINES);
    NEED(fclose(f) == 0 && remove(PATH) == 0);
    return 0;
}

static void put_letters(void *data)
{
    for (int i = 0; i < 5000; i++)
        putc('x', (FILE *)data);
}

static void try_lock(void *data)
{
    Writer *w = data;

    w->worked = ftrylockfile(w->f) != 0;
}

static int threads(void)
{
    int numbers[THREADS];
    FILE *f;

    NEED_WORKS(whole_lines(false));
    NEED_WORKS(whole_lines(true));

    NEED((f = fopen(PATH, "w")));
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_start(put_letters, f, &numbers[i]) == OK);
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_wait(numbers[i], SOON) == OK);
    NEED(ftell(f) == THREADS * 5000);

    Writer other = { f, ' ', false, false };
    flockfile(f);
    NEED(b2h_thread_start(try_lock, &other, &numbers[0]) == OK && b2h_thread_wait(numbers[0], SOON) == OK);
    funlockfile(f);
    NEED(other.worked && ftrylockfile(f) == 0);
    funlockfile(f);
    NEED(fclose(f) == 0 && remove(PATH) == 0);
    return 0;
}

static void wait_for_line(void *data)
{
    char line[10];

    fgets(line, sizeof line, data);
}

static void flush_all(void *unused)
{
    (void)unused;
    fflush(NULL);
}

/* Ends while another thread has the lock of a FILE; with `list`, a third one that of the list of them too. */
static int exit_child(bool list)
{
    int number;
    FILE *in = list ? fdopen(0, "r") : stdin;

    NEED(in && b2h_thread_start(wait_for_line, in, &number) == OK);
    res2h_wait(NULL, 0, 50);
    if (list)
        NEED(b2h_thread_start(flush_all, NULL, &number) == OK);
    res2h_wait(NULL, 0, 50);
    NEED(fputs("kept", stdout) >= 0);
    return 0;
}

static int exit_while_waiting(void)
{
    for (const char *letter = "X\0Y\0"; *letter; letter += 2) {
        Stream *input, *to, *write_out, *from;
        int child;

        NEED(b2h_pipe_create(&input, &to) == OK && b2h_pipe_create(&from, &write_out) == OK);
        NEED(start_child(ITSELF, letter, input, write_out, NULL, &child) && res2h_stream_close(write_out) == OK);
        NEED(comes(from, "kept") && comes_end(from));
        NEED_WORKS(end_of(child));
        NEED(res2h_stream_close(from) == OK && res2h_stream_close(input) == OK && res2h_stream_close(to) == OK);
    }
    return 0;
}

/* So that the kernel's test can look at it. */
static int wait_a_little(void)
{
    Stream *log;

    NEED(putchar(' ') == ' ' && res2h_stream_open("/dev/log", OPEN_WRITE, &log, 0) == OK && send(log, "waiting"));
    res2h_wait(NULL, 0, 300);
    return 0;
}

/* ---- For the times ---- */

static int put_many(void)
{
    for (int i = 0; i < 100000; i++)
        if (putchar('x') == EOF)
            return __LINE__;
    return 0;
}

#define MB (1024 * 1024)

static int make_large(void)
{
    static char part[4096];
    FILE *f = fopen("/tmp/large", "w");

    NEED(f);
    for (int i = 0; i < MB / 4096; i++)
        NEED(fwrite(part, 1, sizeof part, f) == sizeof part);
    return fclose(f) == 0 ? 0 : __LINE__;
}

static int read_large(void)
{
    static char part[4096];
    FILE *f = fopen("/tmp/large", "r");
    size_t all = 0, got;

    NEED(f);
    while ((got = fread(part, 1, sizeof part, f)) > 0)
        all += got;
    return all == MB ? 0 : __LINE__;
}

int main(int count, char **args)
{
    switch (count > 1 ? args[1][0] : '\0') {
    case 'm': return modes();
    case 's': return moves();
    case 'l': return lines();
    case 'b': return buffers();
    case 'f': return full();
    case 'a': return append();
    case 'A': return append_child();
    case 'p': return paths();
    case 'r': return removing();
    case 'n': return renaming();
    case 'd': return devices();
    case 't': return temporary();
    case 'o': return output();
    case 'O': return output_child();
    case 'C': return closed_output_child();
    case 'w': return file_output();
    case 'L': return file_output_child();
    case 'e': return reopening();
    case 'i': return in_memory();
    case 'h': return threads();
    case 'x': return exit_while_waiting();
    case 'X': return exit_child(false);
    case 'Y': return exit_child(true);
    case 'W': return wait_a_little();
    case 'N': return 0; /* only for its time */
    case 'P': return put_many();
    case 'M': return make_large();
    case 'R': return read_large();
    default: return 1;
    }
}
