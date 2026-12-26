/* Runs out of stack. */
int use_all_stack(int depth);

int use_all_stack(int depth)
{
    volatile char used[1024];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        return use_all_stack(depth + 1) + used[0];
    return 0;
}

int main(void)
{
    return use_all_stack(0);
}
