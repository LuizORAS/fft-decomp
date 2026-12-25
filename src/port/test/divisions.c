/* Forms of division in C, each as a function. The PS1's
 * compiler builds these, whose words twin_test.c runs, and so does the
 * port's, whose divisions are divide.h's, against which it compares them. */
#include "psx/types.h"

s32 test_divide_signed(s32 a, s32 b) {
    return a / b;
}

s32 test_divide_signed_remainder(s32 a, s32 b) {
    return a % b;
}

u32 test_divide_unsigned(u32 a, u32 b) {
    return a / b;
}

u32 test_divide_unsigned_remainder(u32 a, u32 b) {
    return a % b;
}

/* The quotient and the remainder of one division. */
s32 test_divide_both(s32 a, s32 b) {
    return a / b * 7 + a % b;
}

/* The displayed charge time (menu_ability_get_ct_display_value). */
s32 test_divide_constant(s32 unused_a, s32 b) {
    return (100 / b) + ((100 % b) != 0);
}

s32 test_divide_halfwords(s16 a, s16 b) {
    return a / b;
}

/* The divisor read from memory in the division itself. */
s32 test_divide_by_memory(s32 a, s32* b) {
    return a / *b;
}

/* A divisor tested after the division. */
s32 test_divide_then_test(s32 a, s32 b) {
    s32 quotient = a / b;

    if (b == 0) {
        quotient += 1000;
    }
    return quotient;
}

/* A division whose operands do not change in a loop that may not run. */
s32 test_divide_in_loop(s32 a, s32 b) {
    s32 sum = 0;
    s32 i;

    for (i = 0; i < (a & 3); i++) {
        sum = sum * 3 + a / b;
    }
    return sum;
}

/* rand() % range, and its negative (battle_map_draw_mesh_and_weather). */
s32 test_divide_range(s32 a, s32 b) {
    return -(a % (0x8c000 / b));
}
