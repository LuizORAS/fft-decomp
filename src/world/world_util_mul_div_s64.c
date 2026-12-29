#include "fft/world.h"

/* The C twin of world_util_mul_div_s64.s, which the port compiles: a * b / c by the same 64 rounds of shift and
 * subtract, so that the retail errors of its negations come out the same (QUIRKS.md). */
s32 world_util_mul_div_s64(s32 a, s32 b, s32 c) {
    long long product = (long long)a * b;
    u32 high = product >> 32;
    u32 low = product;
    s32 negative_product = product < 0;
    s32 negative_divisor = c < 0;
    unsigned long long dividend;
    unsigned long long quotient = 0;
    s32 remainder = 0;
    s32 i;

    if (negative_product) {
        high = ~high;
        low = -low;
        if (low == 0) {
            remainder = 1; /* retail: this carry is high's */
        }
    }
    if (negative_divisor) {
        c = ~c;
        low++; /* retail: this 1 is c's */
    }
    dividend = (unsigned long long)high << 32 | low;
    for (i = 0; i < 64; i++) {
        remainder = remainder << 1 | (s32)(dividend >> 63);
        dividend <<= 1;
        quotient <<= 1;
        if (remainder >= c) {
            remainder -= c;
            quotient |= 1;
        }
    }
    if (negative_product != negative_divisor) {
        s32 quotient_high = quotient >> 32;

        if (quotient_high != 0 && quotient_high != -1) {
            g_world_camera_cross_product_overflow = 1;
        }
        return -(s32)quotient;
    }
    return quotient;
}
