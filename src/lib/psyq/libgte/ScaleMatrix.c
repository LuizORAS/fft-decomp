#include "psx/gte_inline.h"
#include "psx/libgte.h"

/* Scale `camera_matrix`'s rotation by the 4.12 vector at `scale_pointer`, column by column (column j times
 * component j). The battle camera, the battle map draw, GsSortSprite and WLDCORE's map projection use it. */
MATRIX* ScaleMatrix(MATRIX* matrix, VECTOR* scale) {
/* The port multiplies in C as the PS1's code does: two elements to a word, each element times its column's scale,
 * keeping bits 12 to 27 of the low word of the product; the last element is shifted with its sign and stored whole,
 * over the padding after it. */
#ifdef PORT
    static const u8 low_columns[4] = { 0, 2, 1, 0 };
    static const u8 high_columns[4] = { 1, 0, 2, 1 };
    u32* word = (u32*)matrix->m;
    u32 scales[3];
    int i;

    scales[0] = scale->vx;
    scales[1] = scale->vy;
    scales[2] = scale->vz;
    for (i = 0; i < 4; i++) {
        u32 low = (u32)(s16)word[i] * scales[low_columns[i]];
        u32 high = (u32)((s32)word[i] >> 16) * scales[high_columns[i]];
        word[i] = (low >> 12 & 0xffff) | (high >> 12) << 16;
    }
    word[4] = (s32)((u32)(s16)word[4] * scales[2]) >> 12;
    return matrix;
#else
    /* Fixed scratch registers preserve the handwritten multiply/store sequence. */
    register u32 packed __asm__("$8");
    register s32 low __asm__("$9");
    register s32 high __asm__("$10");
    register u32 scale_x __asm__("$11");
    register u32 scale_y __asm__("$12");
    register u32 scale_z __asm__("$13");
    MATRIX* result;
    packed = *(u32*)&matrix->m[0][0];
    scale_x = scale->vx;
    low = packed & 0xffff;
    __asm__("" : "=r"(low) : "0"(low)); /* Keep the retail redundant low-half mask. */
    low = (low << 16) >> 16;
    PSYQ_GTE_MULTU_BEGIN(low, scale_x);
    scale_y = scale->vy;
    /* Keep the Y load before unpacking the high 16 bits. */
    __asm__ volatile("" : : "r"(scale_y));
    high = (s32)packed >> 16;
    scale_z = scale->vz;
    /* Both scale loads precede the next 32-bit matrix value. */
    __asm__ volatile("" : : "r"(scale_y), "r"(scale_z) : "memory");
    packed = *(u32*)&matrix->m[0][2];
    /* This 32-bit value loads before the result-pointer copy. */
    __asm__ volatile("" : "=r"(matrix) : "0"(matrix), "r"(packed) : "memory");
    __asm__("" : "=r"(result) : "0"(matrix)); /* Retail copies the result before the packed stores. */
    PSYQ_GTE_READ_LO(low);
    low = (low >> 12) & 0xffff;
    PSYQ_GTE_MULTU_BEGIN(high, scale_y);
    PSYQ_GTE_READ_LO(high);
    high = (high >> 12) << 16;
    low |= high;
    *(u32*)&matrix->m[0][0] = low;
    low = packed & 0xffff;
    __asm__("" : "=r"(low) : "0"(low));
    low = (low << 16) >> 16;
    PSYQ_GTE_MULTU_BEGIN(low, scale_z);
    high = (s32)packed >> 16;
    packed = *(u32*)&matrix->m[1][1];
    PSYQ_GTE_READ_LO(low);
    low = (low >> 12) & 0xffff;
    PSYQ_GTE_MULTU_BEGIN(high, scale_x);
    PSYQ_GTE_READ_LO(high);
    high = (high >> 12) << 16;
    low |= high;
    *(u32*)&matrix->m[0][2] = low;
    low = packed & 0xffff;
    __asm__("" : "=r"(low) : "0"(low));
    low = (low << 16) >> 16;
    PSYQ_GTE_MULTU_BEGIN(low, scale_y);
    high = (s32)packed >> 16;
    packed = *(u32*)&matrix->m[2][0];
    PSYQ_GTE_READ_LO(low);
    low = (low >> 12) & 0xffff;
    PSYQ_GTE_MULTU_BEGIN(high, scale_z);
    PSYQ_GTE_READ_LO(high);
    high = (high >> 12) << 16;
    low |= high;
    *(u32*)&matrix->m[1][1] = low;
    low = packed & 0xffff;
    __asm__("" : "=r"(low) : "0"(low));
    low = (low << 16) >> 16;
    PSYQ_GTE_MULTU_BEGIN(low, scale_x);
    high = (s32)packed >> 16;
    packed = *(u32*)&matrix->m[2][2];
    PSYQ_GTE_READ_LO(low);
    low = (low >> 12) & 0xffff;
    PSYQ_GTE_MULTU_BEGIN(high, scale_y);
    PSYQ_GTE_READ_LO(high);
    high = (high >> 12) << 16;
    low |= high;
    *(u32*)&matrix->m[2][0] = low;
    low = packed & 0xffff;
    __asm__("" : "=r"(low) : "0"(low));
    low = (low << 16) >> 16;
    PSYQ_GTE_MULTU_BEGIN(low, scale_z);
    PSYQ_GTE_READ_LO(low);
    low >>= 12;
    *(u32*)&matrix->m[2][2] = low;
    return result;
#endif
}
