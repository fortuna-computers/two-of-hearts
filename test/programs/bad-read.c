/* Crashes in line 8. */
int crash(void);

int crash(void)
{
    int *volatile nowhere = (int *)8;

    volatile int value = *nowhere;
    return value;
}

int main(void)
{
    return crash();
}
