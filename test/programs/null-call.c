/* Calls a function that isn't there. */
int main(void)
{
    int (*volatile nothing)(void) = 0;

    return nothing() + 1;
}
