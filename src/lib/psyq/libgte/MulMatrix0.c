#include "psx/gte.h"
#include "psx/libgte.h"

/* Multiply `left`'s rotation by `right`'s into `output`, whose translation is untouched; the GTE's rotation
 * matrix is used for the product. battle_map_draw_mesh_and_weather uses it. */
MATRIX* MulMatrix0(MATRIX* left, MATRIX* right, MATRIX* output) {
/* The port runs the same GTE commands on PSY-Z's GTE. The PS1's code moves whole words: V0's Z takes the next
 * element, or the padding after the last, in its high half, and the last element is stored with its sign over that
 * padding. */
#ifdef PORT
    const u32* in = (const u32*)right;
    u32* out = (u32*)output;
    u32 v0[3][2];
    u32 ir[3][3];
    int column;

    v0[0][0] = (in[0] & 0xffff) | (in[1] & 0xffff0000);
    v0[0][1] = in[3];
    v0[1][0] = in[0] >> 16 | in[2] << 16;
    v0[1][1] = (s16)(in[3] >> 16);
    v0[2][0] = (in[1] & 0xffff) | (in[2] & 0xffff0000);
    v0[2][1] = in[4];
    gte_SetRotMatrix(left);
    for (column = 0; column < 3; column++) {
        Psyz_GteDataWrite(PSYQ_GTE_DATA_VXY0, v0[column][0]);
        Psyz_GteDataWrite(PSYQ_GTE_DATA_VZ0, v0[column][1]);
        gte_rtv0();
        ir[column][0] = Psyz_GteDataRead(PSYQ_GTE_DATA_IR1);
        ir[column][1] = Psyz_GteDataRead(PSYQ_GTE_DATA_IR2);
        ir[column][2] = Psyz_GteDataRead(PSYQ_GTE_DATA_IR3);
    }
    out[0] = (ir[0][0] & 0xffff) | ir[1][0] << 16;
    out[3] = (ir[0][2] & 0xffff) | ir[1][2] << 16;
    out[1] = (ir[2][0] & 0xffff) | ir[0][1] << 16;
    out[2] = (ir[1][1] & 0xffff) | ir[2][1] << 16;
    out[4] = ir[2][2];
    return output;
#else
    /* The destination and exposed retail result remain in a2 and v0. */
    register MATRIX* destination __asm__("$6") = output;
    register MATRIX* result __asm__("$2");
    PSYQ_GTE_LOAD_MATRIX(left, PSYQ_GTE_CTRL_R11_R12, PSYQ_GTE_CTRL_R13_R21, PSYQ_GTE_CTRL_R22_R23,
        PSYQ_GTE_CTRL_R31_R32, PSYQ_GTE_CTRL_R33);
    PSYQ_GTE_MATRIX_COLUMNS(right);
    PSYQ_GTE_MATRIX_STORE(destination);
    result = output;
    __asm__ volatile("" : : "r"(result)); /* Keep the return copy before JR and its empty delay slot. */
    return result;
#endif
}
