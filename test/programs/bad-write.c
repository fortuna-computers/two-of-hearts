/* Crashes in line 8. */
void crash(void);

void crash(void)
{
    int *volatile nowhere = (int *)8;

    *nowhere = 1;
}

int main(void)
{
    crash();
    return 0;
}
