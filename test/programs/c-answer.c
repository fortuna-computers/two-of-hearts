/* Answers each line of its input, until an empty one: test/user/c-library.py. */
#include <stdio.h>
#include <string.h>

int main(void)
{
    char line[100];

    puts("ready");
    while (fgets(line, sizeof line, stdin) && line[0] != '\n') {
        line[strcspn(line, "\n")] = '\0';
        fputs("you wrote: ", stdout);
        puts(line);
    }
    fputs("bye", stdout);
    return 0;
}
