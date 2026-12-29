#include "fft/world.h"

/* The C twin of world_util_cross_product_q12.s, which the port compiles: (a * b - c * d) >> 12, with a flag when the
 * difference's top 20 bits are neither all zeros nor all ones. */
s32 world_util_cross_product_q12(s32 a, s32 b, s32 c, s32 d) {
    long long difference = (long long)a * b - (long long)c * d;
    s32 top = difference >> 44;

    if (top != 0 && top != -1) {
        g_world_camera_cross_product_overflow = 1;
    }
    return difference >> 12;
}
