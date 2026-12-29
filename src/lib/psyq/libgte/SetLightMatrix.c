#include "psx/gte.h"
#include "psx/libgte.h"

/* Load `matrix` as the GTE's light direction matrix. battle_map_draw_mesh_and_weather loads the map's
 * lights this way. */
void SetLightMatrix(MATRIX* matrix) {
/* The port loads PSY-Z's GTE with the same words: the five of the matrix's elements, the last with the padding
 * after it. */
#ifdef PORT
    const u32* word = (const u32*)matrix->m;
    int i;

    for (i = 0; i < 5; i++) {
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_L11_L12 + i, word[i]);
    }
#else
    PSYQ_GTE_LOAD_MATRIX(matrix, PSYQ_GTE_CTRL_L11_L12, PSYQ_GTE_CTRL_L13_L21, PSYQ_GTE_CTRL_L22_L23,
        PSYQ_GTE_CTRL_L31_L32, PSYQ_GTE_CTRL_L33);
#endif
}
