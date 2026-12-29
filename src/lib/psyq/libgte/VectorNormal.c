#include "psx/gte.h"
#include "psx/libgte.h"

/* Scale the 32-bit vector `input` to length 4096 (ONE) into `output` (psyq_gte_normalize_register_vector).
 * About 35 functions (unit steps, the camera, effects) take directions this way. */
long VectorNormal(VECTOR* input, VECTOR* output) {
/* The port does on PSY-Z's GTE what the PS1's code has its worker do (psyq_gte_normalize_register_vector, whose vector
 * comes and goes in registers C has not): the sum of the squares of the components' low halves (SQR), its leading bits
 * counted to an index of the inverse-root table, the components times that entry (GPF), shifted back by half the
 * count, which the R3000 takes from its low 5 bits. The worker's two adds trap past 2^31, which three squares of
 * 16-bit components can reach; here they wrap. */
#ifdef PORT
    s32 x = input->vx;
    s32 y = input->vy;
    s32 z = input->vz;
    s32 sum;
    s32 leading;
    s32 exponent;
    s32 normalized;

    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR1, x);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR2, y);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR3, z);
    Psyz_GteCommand(0xa00428); /* SQR: IR squared, unshifted */
    sum = Psyz_GteDataRead(PSYQ_GTE_DATA_MAC1) + Psyz_GteDataRead(PSYQ_GTE_DATA_MAC2)
        + Psyz_GteDataRead(PSYQ_GTE_DATA_MAC3);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_LZCS, sum);
    leading = Psyz_GteDataRead(PSYQ_GTE_DATA_LZCR) & ~1;
    exponent = (31 - leading) >> 1;
    normalized = leading >= 24 ? (s32)((u32)sum << (leading - 24)) : sum >> (24 - leading);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR0, g_psyq_gte_inv_sqrt_table[normalized - 64]);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR1, x);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR2, y);
    Psyz_GteDataWrite(PSYQ_GTE_DATA_IR3, z);
    Psyz_GteCommand(0x190003d); /* GPF: IR0 times IR, unshifted */
    output->vx = (s32)Psyz_GteDataRead(PSYQ_GTE_DATA_MAC1) >> (exponent & 31);
    output->vy = (s32)Psyz_GteDataRead(PSYQ_GTE_DATA_MAC2) >> (exponent & 31);
    output->vz = (s32)Psyz_GteDataRead(PSYQ_GTE_DATA_MAC3) >> (exponent & 31);
    return sum;
#else
    /* The private worker fixes t0-t2/v0 and saves RA in a3. */
    register s32 x __asm__("$8");
    register s32 y __asm__("$9");
    register s32 z __asm__("$10");
    s32 sum;
    register u32 saved_ra __asm__("$7");
    x = input->vx;
    y = input->vy;
    z = input->vz;
    PSYQ_GTE_SAVE_RA(saved_ra);
    PSYQ_GTE_NORMALIZE_CALL(psyq_gte_normalize_register_vector, x, y, z, sum);
    PSYQ_GTE_RESTORE_RA(saved_ra);
    output->vx = x;
    output->vy = y;
    output->vz = z;
    return sum;
#endif
}
