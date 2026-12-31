/* Can't be loaded: it uses numbers.1, but names only words.1, which needs it. */
#include "../libraries/numbers.h"
#include "../libraries/words.h"

int main(void)
{
    return words_which() + numbers_next();
}
