/* Programs with libraries: how they are connected, how they start, what they may touch, and files that are
 * damaged or missing. */
#include <elf.h>
#include <stdlib.h>

#include "../programs/use-libraries.h"
#include "log.h"
#include "running.h"

/* Is a program that writes to a library's code stopped? On the board the libraries are where it may write. */
#ifdef ESP_PLATFORM
#define LIBRARY_CODE_CLOSED false
#define OVERFLOW "stack overflow"
#else
#define LIBRARY_CODE_CLOSED true
#define OVERFLOW "write to 0x"
#endif
#if defined ESP_PLATFORM && !PROTECT_PROGRAMS /* nothing is closed, and no function can interrupt */
#define PROTECTED false
#else
#define PROTECTED true
#endif

#if UINTPTR_MAX == UINT32_MAX
typedef Elf32_Ehdr Header;
typedef Elf32_Phdr Segment;
#else
typedef Elf64_Ehdr Header;
typedef Elf64_Phdr Segment;
#endif

/* The program's place in the list, and those of its libraries. */
enum { PROGRAM, NUMBERS, WORDS, FILES };

static CodeFile files[FILES];

static CodeFile read_program(const char *name)
{
    CodeFile file = { .name = name };

    file.content = program_file(name, &file.size);
    return file;
}

static CodeFile read_library(const char *name)
{
    CodeFile file = { .name = name };

    file.content = library_file(name, &file.size);
    return file;
}

static CodeStatus try_load(const CodeFile *list, size_t count)
{
    Code *code = NULL;
    CodeStatus status = code_load(list, count, &code);

    CHECK((status == CODE_OK) == (code != NULL));
    if (code)
        code_unload(code);
    return status;
}

static Code *load_all(const char *program)
{
    CodeFile list[FILES] = { read_program(program), files[NUMBERS], files[WORDS] };
    Code *code = NULL;

    CHECK(code_load(list, FILES, &code) == CODE_OK);
    mem_free((void *)list[PROGRAM].content);
    if (!code)
        test_end();
    return code;
}

/* ---- Running ---- */

typedef struct {
    Code *code;
    int what;
    int crash_in;  /* the library whose library_entry must crash, or 0 */
    int entries;   /* how many have run */
    bool asked;    /* main has begun */
    const void *start;
} Use;

static void run_further(Use *use, const long args[6])
{
    static Running further;

    further = (Running){ .code = use->code, .owner = thread_self(),
                         .run = { .run = (void (*)(void *))args[0], .data = (void *)args[1] } };
    further.thread = code_thread_create(use->code, "further", running_thread, &further, NULL, 8192,
                                        PRIORITY_NORMAL);
    CHECK(further.thread != NULL);
    if (further.thread)
        check_finished(finish(&further), 0);
}

static long answer(void *context, long number, const long args[6])
{
    Use *use = context;

    switch (number) {
    case CALL_ENTRY:
        CHECK(!use->asked);
        CHECK(args[0] == ++use->entries); /* numbers.1 first: words.1 needs it */
        CHECK((const void *)args[1] == use->start);
        return args[0] == use->crash_in;
    case CALL_WHAT:
        CHECK(use->entries == 2);
        use->asked = true;
        return use->what;
    case CALL_FROM_LIBRARY:
        return args[0];
    case CALL_OWNED:
        return code_owns_memory((const void *)args[0], 4, false) &&
                       !code_owns_memory((const void *)args[0], 4, true)
                   ? 0 : 1;
    case CALL_THREAD:
        run_further(use, args);
        return 0;
    case CALL_INTERRUPT:
        CHECK(code_set_interrupt((void (*)(void))args[0]) == OK);
        CHECK(code_interrupt(thread_self()));
        return 0;
    }
    CHECK(false);
    return 0;
}

static CodeEnd use(Code *code, int what)
{
    return run(code, answer, &(Use){ .code = code, .what = what });
}

static void write_start(void *context, void *to)
{
    *(ProcessStart *)to = (ProcessStart){ 0 };
    ((Use *)context)->start = to;
}

static void test_connected(void)
{
    Code *code = load_all("use-libraries");
    Use with_start = { .code = code, .what = USE_ALL };
    Running r;

    check_finished(use(code, USE_ALL), 0);
    check_finished(use(code, USE_OWNED), 0);
    check_finished(use(code, USE_THREAD), 0);
    if (PROTECTED)
        check_finished(use(code, USE_INTERRUPT), 0);

    start_running_with(&r, code, &(CodeRun){ .handler = answer, .context = &with_start,
                                            .start_size = sizeof(ProcessStart), .write_start = write_start });
    check_finished(finish(&r), 0);
    CHECK(with_start.start != NULL && with_start.asked);
    code_unload(code);
}

static void test_two_copies(void)
{
    Code *one = load_all("use-libraries"), *other = load_all("use-libraries");

    check_finished(use(one, USE_NEXT), 1);
    check_finished(use(one, USE_NEXT), 2);
    check_finished(use(other, USE_NEXT), 1);
    code_unload(one);
    check_finished(use(other, USE_NEXT), 2);
    code_unload(other);
}

static long ignore(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    return 0;
}

static void test_same_name(void)
{
    static const struct {
        const char *program;
        int result; /* which() in the program, in numbers.1 and in words.1 */
    } cases[] = { { "words-first", 212 }, { "own-which", 312 } };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        Code *code = load_all(cases[i].program);

        check_finished(run(code, ignore, NULL), cases[i].result);
        code_unload(code);
    }
}

/* ---- Crashes ---- */

/* Does `where` say that it was in this function of this file, in this library? The board has only the position. */
static bool is_in(const CodeEnd *end, const char *function, const char *file, const char *library)
{
    char start[64], rest[64];
    unsigned long number;
    int length = 0;

#ifdef ESP_PLATFORM
    (void)function, (void)file;
    snprintf(start, sizeof start, "position 0x");
#else
    snprintf(start, sizeof start, "%s, %s:", function, file);
#endif
    snprintf(rest, sizeof rest, " of %s", library);
    bool right = strncmp(end->where, start, strlen(start)) == 0 &&
                 sscanf(end->where + strlen(start), "%lx%n", &number, &length) == 1 && number > 0 &&
                 strcmp(end->where + strlen(start) + length, rest) == 0;
    if (!right)
        log_error("test", "it crashed in %s", end->where);
    return right;
}

static void check_use_crashes(Code *code, int what, const char *text)
{
    CodeEnd end = use(code, what);

    CHECK(end.reason == CODE_CRASHED && strncmp(end.what, text, strlen(text)) == 0);
}

static void test_crashes(void)
{
    Code *code = load_all("use-libraries");

    for (int library = NUMBERS; library <= WORDS; library++) {
        Use crash = { .code = code, .what = USE_ALL, .crash_in = library };
        CodeEnd end = run(code, answer, &crash);

        CHECK(end.reason == CODE_CRASHED && strcmp(end.what, "write to 0x8") == 0);
        CHECK(crash.entries == library && !crash.asked);
        CHECK(is_in(&end, "library_entry", library == NUMBERS ? "numbers.c" : "words.c", files[library].name));
    }
    CodeEnd bad = use(code, USE_READ_BAD);
    CHECK(bad.reason == CODE_CRASHED && strcmp(bad.what, "read from 0x8") == 0);
    CHECK(is_in(&bad, "numbers_read", "numbers.c", "numbers.1"));
    check_use_crashes(code, USE_OVERFLOW, OVERFLOW);
    if (PROTECTED)
        check_use_crashes(code, USE_WRITE_OWN, "write to 0x");
    check_finished(use(code, USE_ALL), 0);
    if (LIBRARY_CODE_CLOSED)
        check_use_crashes(code, USE_WRITE_LIBRARY, "write to 0x");
    else
        check_finished(use(code, USE_WRITE_LIBRARY), 0);
    code_unload(code);
}

/* Of a whole path only the last part is shown, cut. */
static void test_long_name(void)
{
    CodeFile list[FILES] = { files[PROGRAM], files[NUMBERS], files[WORDS] };
    Code *code = NULL;

    list[NUMBERS].name = "/sd/lib/more-than-thirty-one-characters.1";
    list[NUMBERS].path = "numbers.1";
    CHECK(code_load(list, FILES, &code) == CODE_OK);
    if (!code)
        test_end();
    CodeEnd end = use(code, USE_READ_BAD);
    CHECK(end.reason == CODE_CRASHED && is_in(&end, "numbers_read", "numbers.c", "more-than-thirty-one-characters"));
    code_unload(code);
}

/* ---- What is missing ---- */

static void test_names(void)
{
    const CodeFile *program = &files[PROGRAM], *words = &files[WORDS], *numbers = &files[NUMBERS];
    CodeFile answer_file = read_program("answer");
    const char *name = code_needs(program->content, program->size, 0);

    CHECK(name && strcmp(name, "numbers.1") == 0);
    CHECK(name > (const char *)program->content && name < (const char *)program->content + program->size);
    name = code_needs(program->content, program->size, 1);
    CHECK(name && strcmp(name, "words.1") == 0);
    CHECK(!code_needs(program->content, program->size, 2));
    name = code_needs(words->content, words->size, 0);
    CHECK(name && strcmp(name, "numbers.1") == 0);
    CHECK(!code_needs(words->content, words->size, 1));
    CHECK(!code_needs(numbers->content, numbers->size, 0));
    CHECK(!code_needs(answer_file.content, answer_file.size, 0));
    CHECK(!code_needs("a text", 6, 0));
    mem_free((void *)answer_file.content);
}

static void test_kinds(void)
{
    const CodeFile *program = &files[PROGRAM], *words = &files[WORDS];
    CodeFile wrong[FILES] = { *words, files[NUMBERS], *words };

    CHECK(code_check(program->content, program->size, CODE_PROGRAM) == CODE_OK);
    CHECK(code_check(program->content, program->size, CODE_LIBRARY) == CODE_NOT_A_PROGRAM);
    CHECK(code_check(words->content, words->size, CODE_LIBRARY) == CODE_OK);
    CHECK(code_check(words->content, words->size, CODE_PROGRAM) == CODE_NOT_A_PROGRAM);
    CHECK(code_check(words->content, 100, CODE_LIBRARY) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(wrong, FILES) == CODE_NOT_A_PROGRAM);
    wrong[PROGRAM] = *program;
    wrong[WORDS].content = program->content;
    wrong[WORDS].size = program->size;
    CHECK(try_load(wrong, FILES) == CODE_NO_LIBRARY);
}

static void test_missing(void)
{
    CodeFile not_named[FILES] = { read_program("not-named"), files[NUMBERS], files[WORDS] };
    CodeFile only_words[] = { files[PROGRAM], files[WORDS] };
    CodeFile changed[FILES] = { files[PROGRAM], files[NUMBERS], files[NUMBERS] };

    CHECK(try_load(files, FILES) == CODE_OK);
    size_t before = mem_free_size();
    CHECK(try_load(files, 1) == CODE_NO_LIBRARY);
    CHECK(try_load(files, 2) == CODE_NO_LIBRARY);
    CHECK(try_load(only_words, 2) == CODE_NO_LIBRARY);
    CHECK(try_load(not_named, FILES) == CODE_NO_LIBRARY);
    changed[WORDS].name = "words.1"; /* without the functions of the right one */
    CHECK(try_load(changed, FILES) == CODE_NO_LIBRARY);
    CHECK(mem_free_size() == before);
    mem_free((void *)not_named[PROGRAM].content);
}

/* ---- Damaged files ---- */

static void check_answer(CodeStatus status)
{
    CHECK(status == CODE_OK || status == CODE_NO_LIBRARY || status == CODE_NO_MEMORY);
}

static void test_cut(int library)
{
    CodeFile list[FILES];
    int loaded = 0, refused = 0;

    memcpy(list, files, sizeof list);
    for (size_t cut = 0; cut < files[library].size; cut += 97) {
        char *part = malloc(cut + 1); /* exact, so that reading past it can be noticed */

        memcpy(part, files[library].content, cut);
        list[library].content = part;
        list[library].size = cut;
        code_needs(part, cut, 0);
        CodeStatus status = try_load(list, FILES);
        check_answer(status);
        *(status == CODE_OK ? &loaded : &refused) += 1;
        free(part);
    }
    CHECK(refused > 0);
}

/* Each byte of these, changed. */
static void damage(CodeFile *list, int library, size_t start, size_t size)
{
    uint8_t *bytes = (uint8_t *)list[library].content;

    for (size_t at = start; at < start + size && at < list[library].size; at++) {
        static const uint8_t changes[] = { 0x01, 0x80, 0xff };

        for (size_t i = 0; i < sizeof changes; i++) {
            bytes[at] ^= changes[i];
            for (size_t name = 0; name < 3; name++)
                code_needs(bytes, list[library].size, name);
            check_answer(try_load(list, FILES));
            bytes[at] ^= changes[i];
        }
    }
}

/* The tables are at the start of the file, before the code or, on the board, with it, and in PT_DYNAMIC. */
static void test_damaged(int library)
{
    CodeFile list[FILES];
    Header header;
    bool first = true;

    memcpy(list, files, sizeof list);
    memcpy(&header, files[library].content, sizeof header);
    for (size_t i = 0; i < header.e_phnum; i++) {
        Segment segment;

        memcpy(&segment, (const char *)files[library].content + header.e_phoff + i * sizeof segment,
               sizeof segment);
        if (segment.p_type == PT_DYNAMIC || (segment.p_type == PT_LOAD && first))
            damage(list, library, segment.p_offset, segment.p_filesz);
        if (segment.p_type == PT_LOAD)
            first = false;
    }
    CHECK(!first);
    CHECK(try_load(list, FILES) == CODE_OK);
}

static void test_nothing_left_behind(void)
{
    CHECK(try_load(files, FILES) == CODE_OK); /* frees what threads that ended had */
    size_t before = mem_free_size();
    Code *alone, *all;

    for (int i = 0; i < 100; i++)
        CHECK(try_load(files, FILES) == CODE_OK);
    CHECK(mem_free_size() == before);
    for (int library = NUMBERS; library <= WORDS; library++) {
        test_cut(library);
        test_damaged(library);
    }
    CHECK(mem_free_size() == before);

    CodeFile answer_file = read_program("answer");
    CHECK(code_load(&answer_file, 1, &alone) == CODE_OK && code_load(files, FILES, &all) == CODE_OK);
    CHECK(code_memory(all) > code_memory(alone)); /* the libraries count */
    code_unload(alone);
    code_unload(all);
    mem_free((void *)answer_file.content);
}

void kernel_main(void)
{
    files[PROGRAM] = read_program("use-libraries");
    files[NUMBERS] = read_library("numbers.1");
    files[WORDS] = read_library("words.1");
    test_names();
    test_kinds();
    test_connected();
    test_two_copies();
    test_same_name();
    test_crashes();
    test_long_name();
    test_missing();
    test_nothing_left_behind();
    for (int i = 0; i < FILES; i++)
        mem_free((void *)files[i].content);
    test_end();
}
