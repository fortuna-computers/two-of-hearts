/* What GCC calls on the Nano to turn a double into a long double and back, for core.1 and for programs. The work is
 * done by GCC's own library, which the Makefile links here under these other names (LONG_DOUBLE). */
long double libgcc__extenddftf2(double);
double libgcc__trunctfdf2(long double);

long double __extenddftf2(double);
double __trunctfdf2(long double);

long double __extenddftf2(double number)
{
    return libgcc__extenddftf2(number);
}

double __trunctfdf2(long double number)
{
    return libgcc__trunctfdf2(number);
}
