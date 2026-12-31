/* The programs and libraries that a test uses are inside it: scripts/embed-programs.py. */
#include "test.h"

typedef struct {
    const char *name; /* NULL: the end of the list */
    const char *start, *end;
} TestProgram;

extern const TestProgram test_programs[];

void *program_file(const char *name, size_t *size)
{
    for (const TestProgram *program = test_programs; program->name; program++) {
        if (strcmp(program->name, name) != 0)
            continue;
        *size = (size_t)(program->end - program->start);
        void *content = mem_alloc(*size);
        if (content)
            return memcpy(content, program->start, *size);
        test_print("no memory for the program ");
        test_print(name);
        test_print("\n");
        test_exit(false);
    }
    test_print("the test has no program ");
    test_print(name);
    test_print(": embed-programs.py takes those whose names are texts in its file\n");
    test_exit(false);
}

/* Both are in one list: only the names of libraries end in a number. */
void *library_file(const char *name, size_t *size)
{
    return program_file(name, size);
}
