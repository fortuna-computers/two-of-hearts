/* Names words.1 before numbers.1, and both have which(). */
#include "../libraries/numbers.h"
#include "../libraries/words.h"

int main(void)
{
    return which() * 100 + numbers_which() * 10 + words_which();
}
