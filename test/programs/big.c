/* Its variables alone need all the memory. */
static volatile char big[32 * 1024 * 1024];

int main(void)
{
    return big[0];
}
