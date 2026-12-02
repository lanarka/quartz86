// fmod/fmodf on the x87 FPU. FPREM only reduces the exponent difference by up to 63
// per step, so loop until the C2 flag (partial remainder) clears. Same idiom as glibc.
#include <math.h>

double fmod(double x, double y) {
    double r;
    __asm__ ("1: fprem\n\t"
             "fnstsw %%ax\n\t"
             "sahf\n\t"
             "jp 1b\n\t"
             "fstp %%st(1)"
             : "=t"(r) : "0"(x), "u"(y) : "ax", "st(1)", "cc");
    return r;
}

float fmodf(float x, float y) { return (float)fmod((double)x, (double)y); }
