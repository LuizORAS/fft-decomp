#include "fft/battle.h"
#include "psx/gte_port.h"

/* The C twin of battle_map_queue_textured_quads.s, which the port compiles: battle_map_queue_textured_triangles for the
 * textured quads. */
void battle_map_queue_textured_quads(u32* otag, POLY_GT4* prims, s32 yaw, s32* unused_count) {
    battle_map_mesh_quad_positions_t* positions = g_battle_map_part_textured_quad_positions;
    battle_map_mesh_quad_normals_t* normals = g_battle_map_part_textured_quad_normals;
    s32 count = g_battle_map_part_textured_quad_count;
    s32 eighth = ((yaw - 1) & 0xe00) >> 9;
    s32 diagonal = ((yaw + 0x200) & 0x3ff) == 0 ? (yaw & 0xc00) >> 10 : 4;
    s32 i;
    s32 j;

    D_8012d878++;
    for (i = 0; i < count; i++, positions++, normals++, prims++) {
        SVECTOR* vertices = (SVECTOR*)positions; /* a vertex and the halfword after it */
        s32 flags = positions->polygon_flags & 0x3ffc;
        VECTOR screen[4];
        s32 facing;
        s32 depth;

        for (j = 0; j < 4; j++) {
            gte_ldv0(&vertices[j]);
            gte_rtv0tr();
            gte_stlvnl(&screen[j]);
        }
        /* Retail: a negative x fills the y above it with ones (QUIRKS.md). */
        gte_ldsxy3(
            screen[0].vx | screen[0].vy << 16, screen[1].vx | screen[1].vy << 16, screen[2].vx | screen[2].vy << 16);
        gte_ldsz4(screen[0].vz, screen[1].vz, screen[2].vz, screen[3].vz);
        setXY4(prims, screen[0].vx, screen[0].vy, screen[1].vx, screen[1].vy, screen[2].vx, screen[2].vy, screen[3].vx,
            screen[3].vy);
        if ((flags >> eighth & 4) || (flags >> diagonal & 0x400)) {
            continue;
        }
        gte_nclip();
        gte_stopz(&facing);
        if (facing < 0 || (screen[0].vx < 0 && screen[1].vx < 0 && screen[2].vx < 0 && screen[3].vx < 0)
            || (screen[0].vy < 0 && screen[1].vy < 0 && screen[2].vy < 0 && screen[3].vy < 0)
            || (screen[0].vx >= 640 && screen[1].vx >= 640 && screen[2].vx >= 640 && screen[3].vx >= 640)
            || (screen[0].vy >= 480 && screen[1].vy >= 480 && screen[2].vy >= 480 && screen[3].vy >= 480)) {
            continue;
        }
        gte_avsz4();
        gte_stotz(&depth);
        if (depth >= 384) {
            continue;
        }
        addPrim(&otag[depth], prims);
        if (positions->polygon_flags & 1) {
            gte_ldv3(&normals->vertex[0], &normals->vertex[1], &normals->vertex[2]);
        }
        gte_nct(); /* retail: an unlit polygon's too, for nothing */
        if (positions->polygon_flags & 1) {
            CVECTOR color[3];

            gte_strgb3(&color[0], &color[1], &color[2]);
            setRGB0(prims, color[0].r, color[0].g, color[0].b);
            setRGB1(prims, color[1].r, color[1].g, color[1].b);
            setRGB2(prims, color[2].r, color[2].g, color[2].b);
            gte_ldv0(&normals->vertex[3]);
            gte_ncs();
            gte_strgb(&color[0]);
            setRGB3(prims, color[0].r, color[0].g, color[0].b);
        }
    }
}
