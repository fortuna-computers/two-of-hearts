/* The average of the numbers of its input: test/user/c-library.py. */
#include <stdio.h>

int main(void)
{
    double number, sum = 0;
    int count = 0;

    while (scanf("%lf", &number) == 1) {
        sum += number;
        count++;
    }
    if (count == 0 || !feof(stdin)) {
        fprintf(stderr, "not a number, after %d of them\n", count);
        return 1;
    }
    printf("%d numbers, average %.2f\n", count, sum / count);
    return 0;
}
