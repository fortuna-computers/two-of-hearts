/* Starts a program in a wrong way, which its second argument chooses. Returns the error, if it is
 * still there. */
#include "program.h"

#define BAD ((void *)8)
#define MANY 5000 /* addresses: more than ARGUMENTS_SIZE has room for */
#define LAST_SIZE 1024

/* The linker puts it after all other variables, so the program's memory ends with it. */
__attribute__((common, aligned(16))) char last[LAST_SIZE];

static const char *endless[MANY];

int main(int argc, char **argv)
{
    const char *args[] = { "a", "b", NULL }, *with_bad[] = { "a", BAD, NULL }, *none[] = { NULL };
    ProcessDescription d = { .path = "/tmp/none", .args = args };
    const ProcessDescription *description = &d;
    InheritedResource one = { .label = "output", .open = (Handle *)0x10000 }; /* not open */
    int own, *number = &own;

    if (argc < 2)
        return -1;
    switch (argv[1][0]) {
    case 'd': description = BAD; break;
    case 'n': number = BAD; break;
    case 'p': d.path = BAD; break;
    case 'a': d.args = BAD; break;
    case 'A': d.args = with_bad; break;
    case 'e': d.env = BAD; break;
    case 'E': d.env = with_bad; break;
    case 'f': d.folder = BAD; break;
    case 't': /* a text without an end, up to the end of the memory */
    case 'T': /* the same, but it ends in the last byte */
        for (int i = 0; i < LAST_SIZE; i++)
            last[i] = 'a';
        if (argv[1][0] == 'T')
            last[LAST_SIZE - 1] = '\0';
        d.path = last + 1;
        break;
    case 'l': /* a list without an end, up to the end of the memory */
        for (size_t i = 0; i < LAST_SIZE / sizeof(char *); i++)
            ((const char **)(void *)last)[i] = "";
        d.args = (const char **)(void *)last;
        break;
    case 'm': /* a list without an end that the program does have */
    case 'M':
        for (int i = 0; i < MANY; i++)
            endless[i] = "";
        *(argv[1][0] == 'm' ? &d.args : &d.env) = endless;
        break;
    case '0': d.path = NULL; break;
    case '1': d.args = NULL; break;
    case '2': d.args = none; break;
    case 'r': d.resource_count = 1; break;
    case 'c': d.resource_count = -1; break;
    case 'R': /* a bad address for the list, or for a label */
    case 'L':
    case 'H':
    case 'C':
        d.resources = argv[1][0] == 'R' ? BAD : &one;
        d.resource_count = argv[1][0] == 'C' ? INHERITED_MOST + 1 : 1;
        if (argv[1][0] == 'L')
            one.label = BAD;
        break;
    case 'o': break; /* only the file is missing */
    default: return -1;
    }
    return process_start(description, number);
}
