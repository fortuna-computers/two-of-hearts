/* Has a function with the name of one of its libraries', and theirs aren't changed by it. */
#include "../libraries/numbers.h"
#include "../libraries/words.h"

__attribute__((visibility("default"))) int which(void)
{
    return 3;
}

int main(void)
{
    return which() * 100 + numbers_which() * 10 + words_which();
}
