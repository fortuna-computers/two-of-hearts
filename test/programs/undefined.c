/* Calls a function that it doesn't have. The emulator has one with the same name, which isn't for programs. */
#include <stddef.h>

size_t strlen(const char *text);

int main(void)
{
    const char *volatile text = "text";

    return (int)strlen(text);
}
