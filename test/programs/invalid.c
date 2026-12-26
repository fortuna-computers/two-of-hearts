/* Runs the instruction that GCC puts where the code must never arrive. */
int main(void)
{
    __builtin_trap();
}
