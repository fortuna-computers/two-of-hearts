/* Passes the end of its stack by many KB at once. */
int use_20_kb(int depth);

int use_20_kb(int depth)
{
    volatile char used[20 * 1024];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        return use_20_kb(depth + 1) + used[0];
    return 0;
}

int main(void)
{
    return use_20_kb(0);
}
