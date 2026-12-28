/* Uses 40 KB of its stack in two functions, and runs out of it in small steps. */
int use_the_rest(int depth);
int use_20_kb(int depth);

int use_the_rest(int depth)
{
    volatile char used[200];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        return use_the_rest(depth + 1) + used[0];
    return 0;
}

int use_20_kb(int depth)
{
    volatile char used[20 * 1024];

    used[0] = (char)depth;
    used[sizeof used - 1] = 1;
    return (depth < 1 ? use_20_kb(depth + 1) : use_the_rest(0)) + used[0];
}

int main(void)
{
    return use_20_kb(0);
}
