/* The functions of posix.1 that find and make names, compared with Linux (posix-compare.h): the place in a listing, glob,
 * nftw, temporary files, and err.h. Without arguments: all that is compared. With a letter: what only we have, and the
 * times. test/kernel/posix-more.c starts it. */
#ifndef ON_LINUX
#include "posix-names-linux.h"
#define ITSELF "/tmp/posix-names.prog"
#else
#pragma GCC diagnostic ignored "-Wdeprecated-declarations" /* readdir_r */
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <dirent.h>
#include <err.h>
#include <ftw.h>
#include <glob.h>
#include <limits.h>
#include <locale.h>
#include <time.h>

#define SAY_TEXT(call) say(__LINE__, NULL, "%s: %s", #call, call)
#define TEXT_OURS(ours, call) say(__LINE__, #call ": " ours, "%s: %s", #call, call)

static void make_file(const char *path)
{
    make_text(path, "", 0644);
}

/* Each with a zero, and one more after the last. */
static void make_all(const char *names)
{
    for (; *names; names += strlen(names) + 1)
        if (names[strlen(names) - 1] == '/')
            MUST(mkdir(names, 0755) == 0);
        else
            make_file(names);
}

static void remove_all(const char *names)
{
    for (; *names; names += strlen(names) + 1)
        MUST(remove(names) == 0);
}

static int by_text(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* ---- The place in a listing ---- */

#define MANY 100

static void places(void)
{
    char name[20], order[MANY + 2][20], seen[MANY + 2] = "";
    struct dirent *entry, own, *result;
    struct dirent **list;
    long at[MANY + 3];
    DIR *listing;
    int count = 0;

    MUST(mkdir("many", 0755) == 0);
    for (int i = 0; i < MANY; i++) {
        snprintf(name, sizeof name, "many/f%d", i);
        make_file(name);
    }
    MUST((listing = opendir("many")) != NULL);
    at[0] = telldir(listing);
    while ((entry = readdir(listing))) {
        MUST(count < MANY + 2 && strlen(entry->d_name) < sizeof order[0]);
        strcpy(order[count++], entry->d_name);
        at[count] = telldir(listing);
    }
    SAY("%d names", count);
    for (int i = 0; i < count; i++)
        if (order[i][0] == 'f')
            seen[atoi(order[i] + 1)]++;
    for (int i = 0; i < MANY; i++)
        MUST(seen[i] == 1);
    /* Back and forth, from the end too. */
    for (int i = 0; i < 40; i++) {
        const int place = i * 37 % count;

        seekdir(listing, at[place]);
        MUST(telldir(listing) == at[place]);
        MUST((entry = readdir(listing)) && strcmp(entry->d_name, order[place]) == 0);
        MUST(telldir(listing) == at[place + 1]);
    }
    seekdir(listing, at[count]);
    errno = 0;
    SAY("at the end: %s, %d", readdir(listing) ? "a name" : "nothing", errno);
    seekdir(listing, at[0]);
    MUST((entry = readdir(listing)) && strcmp(entry->d_name, order[0]) == 0);
    rewinddir(listing);
    MUST(telldir(listing) == at[0]);

    count = 0;
    errno = EIO;
    while (readdir_r(listing, &own, &result) == 0 && result == &own)
        MUST(strcmp(own.d_name, order[count++]) == 0);
    SAY("readdir_r: %d names, %s, %s", count, result ? "a name" : "nothing", error_name());
    CALL(closedir(listing));
    for (int i = 0; i < MANY; i++) {
        snprintf(name, sizeof name, "many/f%d", i);
        MUST(unlink(name) == 0);
    }

    make_all("many/f10\0many/f9\0many/f010\0many/g\0");
    CALL(count = scandir("many", &list, NULL, versionsort));
    for (int i = 0; i < count; i++) {
        SAY("%s", list[i]->d_name);
        free(list[i]);
    }
    free(list);
    remove_all("many/f10\0many/f9\0many/f010\0many/g\0many\0");
}

/* ---- glob ---- */

static int error_answer;
static char error_told[100];

static int on_error(const char *path, int error)
{
    errno = error;
    snprintf(error_told, sizeof error_told, " told of %s %s", path, error_name());
    return error_answer;
}

static const char *globbed(const glob_t *found, int result)
{
    static char text[240];
    int at = snprintf(text, sizeof text, "%s", result == 0 ? "" : result == GLOB_NOMATCH ? "no match" :
                      result == GLOB_ABORTED ? "aborted" : "no memory");

    for (size_t i = 0; result == 0 && i < found->gl_offs + found->gl_pathc; i++)
        at += snprintf(text + at, sizeof text - (size_t)at, "%s ", found->gl_pathv[i] ? found->gl_pathv[i] : "NULL");
    if (result == 0)
        MUST(found->gl_pathv[found->gl_offs + found->gl_pathc] == NULL);
    snprintf(text + at, sizeof text - (size_t)at, "%s", error_told);
    return text;
}

static const char *matches(const char *pattern, int flags)
{
    glob_t found = { 0 };
    const int result = glob(pattern, flags, on_error, &found);

    if (result == 0 && flags & GLOB_NOSORT)
        qsort(found.gl_pathv, found.gl_pathc, sizeof found.gl_pathv[0], by_text);

    const char *text = globbed(&found, result);

    if (result == 0)
        globfree(&found);
    *error_told = '\0';
    return text;
}

#define GLOB_NAMES "a\0abc\0b.c\0c.c\0.hidden\0one/\0one/x\0one/y\0two/\0two/x\0two/.x\0two/deep/\0two/deep/x\0w[1]\0z*\0é\0A7\0"

static void patterns(void)
{
    /* A name with `*` can't be on a card, but in /tmp. */
    const char *const names = GLOB_NAMES;
    const char *backwards[20];
    glob_t found = { 0 };
    char full[100];
    int count = 0;

    make_all(names);
    MUST(symlink("one", "to-one") == 0 && symlink("none", "to-none") == 0);

    SAY_TEXT(matches("*", 0));
    SAY_TEXT(matches("?", 0));
    SAY_TEXT(matches("a*", 0));
    SAY_TEXT(matches("*.c", 0));
    SAY_TEXT(matches("[a-c]", 0));
    SAY_TEXT(matches("[a-c]*", 0));
    SAY_TEXT(matches("[!a-c]*", 0));
    SAY_TEXT(matches("[[:upper:]][[:digit:]]", 0));
    SAY_TEXT(matches("[[:alpha:]]", 0));
    SAY_TEXT(matches("[[:punct:]]*", GLOB_PERIOD));
    SAY_TEXT(matches("[[:nothing:]]*", 0));
    SAY_TEXT(matches("*/x", 0));
    /* musl also tells the function of a match that is no folder, here to-none. */
    TEXT_OURS("one/x one/y to-one/x to-one/y two/deep two/x  told of to-none/ ENOENT", matches("*/*", 0));
    TEXT_OURS("aborted told of to-none/ ENOENT", matches("to-n*/*", GLOB_ERR));
    SAY_TEXT(matches("*/", 0));
    SAY_TEXT(matches("two/*/x", 0));
    SAY_TEXT(matches("two//x", 0));
    SAY_TEXT(matches("./o*/y", 0));
    SAY_TEXT(matches(".h*", 0));
    SAY_TEXT(matches("two/.x*", 0));
    SAY_TEXT(matches("a", 0));
    SAY_TEXT(matches("to-n*", 0));
    SAY_TEXT(matches("to-none", 0));
    SAY_TEXT(matches("nothing*", 0));
    SAY_TEXT(matches("nothing", 0));
    SAY_TEXT(matches("", 0));
    SAY_TEXT(matches("w\\[1]", 0));
    SAY_TEXT(matches("w[1]", 0));
    SAY_TEXT(matches("z\\*", 0));
    SAY_TEXT(matches("z\\*", GLOB_NOESCAPE));
    SAY_TEXT(matches("[", GLOB_NOCHECK));

    SAY_TEXT(matches("*", GLOB_MARK));
    SAY_TEXT(matches("one", GLOB_MARK));
    SAY_TEXT(matches("to-*", GLOB_MARK));
    SAY_TEXT(matches("*", GLOB_NOSORT));
    SAY_TEXT(matches("nothing*", GLOB_NOCHECK));
    SAY_TEXT(matches("\\*x", GLOB_NOCHECK));
    SAY_TEXT(matches("a*", GLOB_NOCHECK));

    /* What can't be listed: the function's answer, or GLOB_ERR, ends it. */
    TEXT_OURS("no match told of none/ ENOENT", matches("none/*", 0)); /* Linux: of none */
    TEXT_OURS("aborted told of none/ ENOENT", matches("none/*", GLOB_ERR));
    error_answer = 1;
    TEXT_OURS("aborted told of none/ ENOENT", matches("none/*", 0));
    error_answer = 0;

    snprintf(full, sizeof full, "%s/a*", compare_folder);
    CALL(glob(full, 0, NULL, &found));
    SAY("%d %s", (int)found.gl_pathc, strrchr(found.gl_pathv[1], '/'));
    globfree(&found);
    CALL(glob("/d[e]v/nul[l]", 0, NULL, &found));
    SAY("%d %s", (int)found.gl_pathc, found.gl_pathv[0]);
    globfree(&found);

    found = (glob_t){ .gl_offs = 2 };
    CALL(glob("*.c", GLOB_DOOFFS, NULL, &found));
    SAY_TEXT(globbed(&found, 0));
    CALL(glob("a*", GLOB_DOOFFS | GLOB_APPEND, NULL, &found));
    SAY_TEXT(globbed(&found, 0));
    CALL(glob("nothing*", GLOB_DOOFFS | GLOB_APPEND, NULL, &found));
    CALL(glob("nothing*", GLOB_DOOFFS | GLOB_APPEND | GLOB_NOCHECK, NULL, &found));
    SAY_TEXT(globbed(&found, 0));
    globfree(&found);

    MUST(setenv("HOME", "two", 1) == 0);
    SAY_TEXT(matches("~", GLOB_TILDE));
    SAY_TEXT(matches("~/x", GLOB_TILDE));
    SAY_TEXT(matches("~/d*", GLOB_TILDE | GLOB_MARK));
    SAY_TEXT(matches("~", 0));
    SAY_TEXT(matches("~nobody-of-this-name/x", GLOB_TILDE_CHECK));

    MUST(unlink("to-one") == 0 && unlink("to-none") == 0);
    for (const char *name = names; *name; name += strlen(name) + 1)
        backwards[count++] = name;
    while (count > 0)
        MUST(remove(backwards[--count]) == 0);
}

/* ---- nftw ---- */

#define MOST_LINES 40

static char *walked[MOST_LINES];
static int walked_count, end_at;
static bool with_folder;

static int on_thing(const char *path, const struct stat *is, int type, struct FTW *where)
{
    static const char *const types[] = { [FTW_F] = "F", [FTW_D] = "D", [FTW_DNR] = "DNR", [FTW_NS] = "NS", [FTW_SL] = "SL",
                                         [FTW_DP] = "DP", [FTW_SLN] = "SLN" };
    char line[300], folder[PATH_MAX] = "";

    if (with_folder)
        MUST(realpath(".", folder) && strncmp(folder, compare_folder, strlen(compare_folder)) == 0);
    MUST(walked_count < MOST_LINES);
    snprintf(line, sizeof line, "%d %s %s at %d%s%s%s", where->level, types[type], path, where->base,
             S_ISDIR(is->st_mode) ? " folder" : S_ISLNK(is->st_mode) ? " link" : "", with_folder ? " in " : "",
             with_folder ? folder + strlen(compare_folder) : "");
    MUST((walked[walked_count++] = strdup(line)) != NULL);
    return walked_count == end_at ? 77 : 0;
}

/* The order is the folder's, so the lines are sorted. What comes before what is looked at first. */
static void walk(int source_line, const char *path, int most_open, int flags)
{
    walked_count = 0;
    errno = 0;

    const int result = nftw(path, on_thing, most_open, flags);

    say(source_line, NULL, "nftw of %s, %d, %d: %s, %d things", path, most_open, flags, result_text(result), walked_count);
    for (int i = 0; i < walked_count; i++)
        for (int j = i + 1; j < walked_count; j++) {
            char *of_i = strdup(walked[i]), *of_j = strdup(walked[j]);
            char *path_i = strchr(strchr(of_i, ' ') + 1, ' ') + 1, *path_j = strchr(strchr(of_j, ' ') + 1, ' ') + 1;

            MUST(of_i && of_j);
            *strstr(path_i, " at ") = *strstr(path_j, " at ") = '\0';

            /* A folder comes before what it has, or after it with FTW_DEPTH. */
            const char *later = flags & FTW_DEPTH ? path_i : path_j, *first = flags & FTW_DEPTH ? path_j : path_i;
            const size_t length = strlen(later);

            MUST(strncmp(later, first, length) != 0 || first[length] != '/');
            free(of_i);
            free(of_j);
        }
    qsort(walked, (size_t)walked_count, sizeof walked[0], by_text);
    for (int i = 0; i < walked_count; i++) {
        say(source_line, NULL, "%s", walked[i]);
        free(walked[i]);
    }
}

static int count_things(const char *path, const struct stat *is, int type)
{
    (void)path, (void)is;
    walked_count += type == FTW_F || type == FTW_D || type == FTW_SL || type == FTW_SLN;
    return 0;
}

static int remove_thing(const char *path, const struct stat *is, int type, struct FTW *where)
{
    (void)is, (void)where;
    walked_count++;
    return type == FTW_DP ? rmdir(path) : unlink(path);
}

/* What nftw is most used for. With a full path, the folders can go while it is in them. */
static void removing(void)
{
    char full[60], folder[60];

    snprintf(full, sizeof full, "%s/r", compare_folder);
    for (int i = 0; i < 2; i++) {
        make_all("r/\0r/f\0r/a/\0r/a/f\0r/a/b/\0r/a/b/f\0");
        MUST(symlink("..", "r/a/up") == 0);
        walked_count = 0;
        CALL(i == 0 ? nftw("r", remove_thing, 10, FTW_PHYS | FTW_DEPTH)
                    : nftw(full, remove_thing, 10, FTW_PHYS | FTW_DEPTH | FTW_CHDIR));
        SAY("%d", walked_count);
        CALL(access("r", F_OK));
        MUST(getcwd(folder, sizeof folder) && strcmp(folder, compare_folder) == 0);
    }
}

static void trees(void)
{
    char folder[60];

    make_all("t/\0t/f\0t/a/\0t/a/f\0t/a/b/\0t/a/b/c/\0t/a/b/c/f\0t/empty/\0other/\0other/in\0");
    MUST(symlink("../other", "t/to-other") == 0 && symlink("f", "t/to-file") == 0 && symlink("none", "t/to-none") == 0);

    for (int flags = 0; flags < 16; flags++) { /* all of PHYS, MOUNT, CHDIR and DEPTH, each with each */
        with_folder = flags & FTW_CHDIR;
        walk(__LINE__, "t", 10, flags);
        MUST(getcwd(folder, sizeof folder) && strcmp(folder, compare_folder) == 0);
    }
    with_folder = true;
    walk(__LINE__, "t/a/b", 10, FTW_PHYS | FTW_CHDIR);
    walk(__LINE__, "./t/a", 10, FTW_PHYS | FTW_CHDIR | FTW_DEPTH);
    with_folder = false;
    walk(__LINE__, "t/f", 10, FTW_PHYS);
    walk(__LINE__, "t/to-file", 10, FTW_PHYS);
    walk(__LINE__, "t/to-file", 10, 0);
    walk(__LINE__, "none", 10, FTW_PHYS);
    walk(__LINE__, "", 10, 0);

    /* A function that ends it. In a chain only one order is possible. */
    end_at = 3;
    walk(__LINE__, "t/a/b", 10, FTW_PHYS);
    end_at = 2;
    walk(__LINE__, "t/a/b", 10, FTW_PHYS | FTW_DEPTH | FTW_CHDIR);
    MUST(getcwd(folder, sizeof folder) && strcmp(folder, compare_folder) == 0);
    end_at = 0;

    /* The links aren't followed, as in musl; Linux does. */
    walked_count = 0;
    CALL(ftw("t/a", count_things, 10));
    SAY("%d", walked_count);
    walked_count = 0;
    CALL(ftw("t", count_things, 10));
    SAY_OURS("11", "%d", walked_count);

    /* A link to a folder above: each folder is entered once. Here the link itself is told of too. */
    MUST(symlink("..", "t/a/b/up") == 0);
    walk(__LINE__, "t", 10, FTW_PHYS);
    walked_count = 0;
    CALL(nftw("t", on_thing, 10, 0));
    SAY_OURS("13", "%d", walked_count);
    while (walked_count > 0)
        free(walked[--walked_count]);
    /* As deep as it may have folders open, in musl. */
    CALL(nftw("t", on_thing, 2, FTW_PHYS));
    SAY_OURS("9", "%d", walked_count);
    while (walked_count > 0)
        free(walked[--walked_count]);

    remove_all("t/a/b/up\0t/to-other\0t/to-file\0t/to-none\0other/in\0other\0t/empty\0t/a/b/c/f\0t/a/b/c\0t/a/b\0t/a/f\0"
               "t/a\0t/f\0t\0");
}

/* ---- Temporary names ---- */

/* The name with its new letters as X, if they are letters. */
static const char *form_of(const char *name, int end)
{
    static char text[60];
    char *from;

    snprintf(text, sizeof text, "%s", name);
    from = text + strlen(text) - end - 6;
    for (int i = 0; strlen(text) >= 6 && i < 6; i++) {
        const char c = from[i];

        if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && (c < '0' || c > '9'))
            return text;
    }
    if (strcmp(from, "XXXXXX") == 0)
        return "not changed";
    memset(from, 'X', 6);
    return text;
}

static int mode_of(const char *path)
{
    struct stat is;

    return lstat(path, &is) < 0 ? -1 : (int)is.st_mode;
}

static void try_temporary(int source_line, int file, const char *name, int end)
{
    struct stat is, there;
    char text[4] = "";

    MUST(file >= 0 && fstat(file, &is) == 0 && lstat(name, &there) == 0);
    say(source_line, NULL, "%s, %s, size %d, %d, flags %x %d", form_of(name, end), S_ISREG(is.st_mode) ? "file" : "other",
        (int)is.st_size, is.st_ino == there.st_ino && is.st_dev == there.st_dev,
        fcntl(file, F_GETFL) & (O_ACCMODE | O_APPEND), fcntl(file, F_GETFD));
    say(source_line, "644", "%o", (unsigned)mode_of(name) & 0777); /* of the permissions only two marks are kept */
    MUST(write(file, "abc", 3) == 3 && lseek(file, 0, SEEK_SET) == 0 && read(file, text, 3) == 3);
    MUST(strcmp(text, "abc") == 0 && close(file) == 0 && unlink(name) == 0);
}

static void temporary(void)
{
    char name[40], other[40];
    int file, second;

#define WITH(text) (strcpy(name, text))
    file = mkstemp(WITH("m-XXXXXX"));
    try_temporary(__LINE__, file, name, 0);
    file = mkstemp(WITH("XXXXXX"));
    try_temporary(__LINE__, file, name, 0);
    file = mkostemp(WITH("o-XXXXXX"), O_APPEND | O_CLOEXEC);
    try_temporary(__LINE__, file, name, 0);
    file = mkstemps(WITH("s-XXXXXX.txt"), 4);
    try_temporary(__LINE__, file, name, 4);
    file = mkostemps(WITH("XXXXXX.c"), 2, O_CLOEXEC);
    try_temporary(__LINE__, file, name, 2);
    MUST((file = mkstemp(WITH("two-XXXXXX"))) >= 0);
    strcpy(other, name);
    MUST((second = mkstemp(WITH("two-XXXXXX"))) >= 0 && strcmp(name, other) != 0);
    MUST(close(file) == 0 && close(second) == 0 && unlink(name) == 0 && unlink(other) == 0);

    CALL(mkstemp(WITH("no")));
    CALL(mkstemp(WITH("m-XXXXX")));
    CALL(mkstemp(WITH("m-XXXXXXy")));
    CALL(mkstemp(WITH("none/XXXXXX")));
    SAY_OURS("none/XXXXXX", "%s", name); /* Linux leaves its last try */
    CALL(mkstemps(WITH("s-XXXXXX.txt"), 3));
    CALL(mkstemps(WITH("s-XXXXXX.txt"), 9));
    CALL(mkostemp(WITH("m"), 0));

    MUST(mkdtemp(WITH("d-XXXXXX")) == name);
    SAY("%s %s", form_of(name, 0), S_ISDIR(mode_of(name)) ? "folder" : "other");
    SAY_OURS("755", "%o", (unsigned)mode_of(name) & 0777);
    CALL(rmdir(name));
    CALL(mkdtemp(WITH("d-XXXXXx")) != NULL);
    CALL(mkdtemp(WITH("none/XXXXXX")) != NULL);
    SAY_OURS("none/XXXXXX", "%s", name);

    MUST(mktemp(WITH("t-XXXXXX")) == name);
    SAY("%s %d", form_of(name, 0), mode_of(name));
    MUST(mktemp(WITH("t-XXXXX")) == name);
    SAY("'%s' %s", name, error_name());
#undef WITH
}

/* ---- Messages ---- */

static void with_list(void (*function)(const char *, va_list), const char *format, ...)
{
    va_list values;

    va_start(values, format);
    function(format, values);
    va_end(values);
}

static _Noreturn void end_with_list(void (*function)(int, const char *, va_list), int result, const char *format, ...)
{
    va_list values;

    va_start(values, format);
    function(result, format, values);
    abort();
}

/* The child's part. */
static int message(int which)
{
    errno = ENOENT;
    switch (which) {
    case 0: warn("the file %s, %d", "x", 5); return 20;
    case 1: warnx("the file %s, %d", "x", 5); return 21;
    case 2: warn(NULL); return 22;
    case 3: warnx(NULL); return 23;
    case 4: with_list(vwarn, "%s", "by a list"); return 24;
    case 5: with_list(vwarnx, "%s", "by a list"); return 25;
    case 6: err(3, "the file %s", "x");
    case 7: errx(4, "the file %s", "x");
    case 8: err(5, NULL);
    case 9: end_with_list(verr, 6, "%s", "by a list");
    case 10: end_with_list(verrx, 7, "%s", "by a list");
    }
    return 99;
}

static void messages(void)
{
    static const char *const names[] = { "again", "a-name" };

    for (int i = 0; i <= 11; i++) {
        char number[8];
        char *args[] = { (char *)names[i == 11], "message", number, NULL };
        posix_spawn_file_actions_t actions;
        pid_t child;

        snprintf(number, sizeof number, "%d", i % 11);
        MUST(posix_spawn_file_actions_init(&actions) == 0);
        MUST(posix_spawn_file_actions_addopen(&actions, 2, "said", O_WRONLY | O_CREAT | O_TRUNC, 0644) == 0);
        MUST(posix_spawn(&child, CHILD, &actions, NULL, args, environ) == 0);
        posix_spawn_file_actions_destroy(&actions);

        const char *end = end_of(child);

        SAY("%d: %s, %s", i, end, text_of("said"));
    }
    MUST(unlink("said") == 0);
}

static int compare(void)
{
    MUST(setlocale(LC_CTYPE, "C.UTF-8") != NULL); /* ours is always that */
    umask(022);
    compare_begin();
    children_begin();
    places();
    MUST(unlink("child") == 0); /* so that the listings of `*` don't have it */
    patterns();
    trees();
    removing();
    children_begin();
    temporary();
    messages();
    children_end();
    return compare_end();
}

/* ---- Only for us ---- */

#ifndef ON_LINUX

static int things;

static int count_all(const char *path, const struct stat *is, int type, struct FTW *where)
{
    (void)path, (void)is, (void)where;
    MUST(type != FTW_NS && type != FTW_DNR);
    things++;
    return 0;
}

/* The folders that Linux doesn't have, and what is added or removed meanwhile. */
static int only_ours(void)
{
    glob_t found;
    DIR *listing;
    struct dirent *entry;
    char names[3][20];

    /* In /dev the type is only known by opening: a stream isn't marked as a folder. */
    MUST(glob("/dev/nul*", GLOB_MARK, NULL, &found) == 0 && found.gl_pathc == 1);
    MUST(strcmp(found.gl_pathv[0], "/dev/null") == 0);
    globfree(&found);
    MUST(glob("/rom/l[i]b/posix*", 0, NULL, &found) == 0 && found.gl_pathc == 1);
    MUST(strcmp(found.gl_pathv[0], "/rom/lib/posix.1") == 0);
    globfree(&found);
    MUST(glob("/r?m", GLOB_MARK, NULL, &found) == 0 && strcmp(found.gl_pathv[0], "/rom/") == 0);
    globfree(&found);
    MUST(nftw("/rom/lib", count_all, 5, FTW_MOUNT) == 0 && things > 5);

    /* Without HOME it is /home, which is on the card. */
    MUST(mkdir("/sd/home", 0755) == 0);
    make_file("/sd/home/x");
    MUST(unsetenv("HOME") == 0 && glob("~/?", GLOB_TILDE, NULL, &found) == 0 && found.gl_pathc == 1);
    MUST(strcmp(found.gl_pathv[0], "/home/x") == 0);
    globfree(&found);
    MUST(glob("~user/x", GLOB_TILDE, NULL, &found) == 0 && strcmp(found.gl_pathv[0], "/home/x") == 0);
    globfree(&found);
    MUST(glob("~nobody-here/x", GLOB_TILDE, NULL, &found) == GLOB_NOMATCH);
    MUST(unlink("/sd/home/x") == 0 && rmdir("/sd/home") == 0);

    /* Letters that aren't ASCII are in [[:alpha:]], and have no case. */
    MUST(mkdir("/tmp/letters", 0755) == 0);
    make_file("/tmp/letters/água");
    MUST(glob("/tmp/letters/[[:alpha:]]gua", 0, NULL, &found) == 0 && found.gl_pathc == 1);
    globfree(&found);
    MUST(glob("/tmp/letters/[[:lower:]]gua", 0, NULL, &found) == GLOB_NOMATCH);
    MUST(unlink("/tmp/letters/água") == 0);

    /* The place is a count, so after a change other names come, but it always ends. */
    make_all("/tmp/letters/a\0/tmp/letters/b\0/tmp/letters/c\0");
    MUST((listing = opendir("/tmp/letters")) != NULL && telldir(listing) == 0);
    for (int i = 0; (entry = readdir(listing)); i++)
        if (i >= 2)
            strcpy(names[i - 2], entry->d_name);
    MUST(telldir(listing) == 5 && unlink("/tmp/letters/a") == 0);
    seekdir(listing, 4);
    MUST(telldir(listing) == 4 && readdir(listing) == NULL);
    seekdir(listing, 5);
    MUST(telldir(listing) == 4 && closedir(listing) == 0);
    remove_all("/tmp/letters/b\0/tmp/letters/c\0/tmp/letters\0");
    return 0;
}

static long long now_us(void)
{
    struct timespec now;

    MUST(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return now.tv_sec * 1000000LL + now.tv_nsec / 1000;
}

/* With 100 files in this folder, which must be there. Written in the log. */
static int times(const char *in)
{
    char name[20], line[120];
    glob_t found;
    long long start;

    MUST(chdir(in) == 0 && mkdir("timed", 0755) == 0 && chdir("timed") == 0);
    for (int i = 0; i < MANY; i++) {
        snprintf(name, sizeof name, "f%d", i);
        make_file(name);
    }
    start = now_us();
    MUST(glob("*", 0, NULL, &found) == 0 && found.gl_pathc == MANY);
    globfree(&found);

    const long long by_glob = now_us() - start;

    start = now_us();
    MUST(nftw(".", count_all, 5, FTW_PHYS) == 0 && things == MANY + 1);

    const long long by_nftw = now_us() - start;

    things = 0;
    start = now_us();
    MUST(nftw(".", count_all, 5, FTW_PHYS | FTW_CHDIR) == 0 && things == MANY + 1);
    snprintf(line, sizeof line, "100 files in %s: glob %lld us, nftw %lld us, with FTW_CHDIR %lld us", in, by_glob, by_nftw,
             now_us() - start);
    b2h_log(line);
    for (int i = 0; i < MANY; i++) {
        snprintf(name, sizeof name, "f%d", i);
        MUST(unlink(name) == 0);
    }
    MUST(chdir("..") == 0 && rmdir("timed") == 0);
    return 0;
}

#endif

int main(int count, char **args)
{
    if (count > 2 && strcmp(args[1], "message") == 0)
        return message(atoi(args[2]));
    if (count < 2)
        return compare();
#ifndef ON_LINUX
    switch (*args[1]) {
    case 'o': return only_ours();
    case 't': return times(count > 2 ? args[2] : "/tmp");
    }
#endif
    return 1;
}
