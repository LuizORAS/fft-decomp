/* The test of the port's C of what the PS1 runs in assembly: the C twins of
 * the routines, the C under PORT of the C functions that hold assembly, and
 * the GTE operations (gte_operations.c). The words of each (twin_code.h,
 * which make build EDITION=port writes from the PS1's build) run through a
 * small interpreter of the R3000, then the port's code runs, over the same
 * RAM, GTE and arguments, drawn at random. The RAM, the GTE's registers and
 * the result must agree, and every instruction of a routine must have run.
 * The interpreter also stops on what the PS1 would not do as written: a
 * register read in the delay slot of its load, an unaligned access, an add
 * that traps, a callee-saved register not restored. The GTE is PSY-Z's on
 * both sides.
 *
 * The thread switches run as the game's threads do (threads.c): at each one
 * the routine's words say which thread goes on, and that one must, with its
 * stack as it left it. Last, the reset (reset.c) goes back to the game loop.
 *
 *   fft_twin_test [SCALE [SEED]]
 *
 * SCALE multiplies the runs. The last line starts "twin test: passed" when
 * all agree; the status is 1 when something differs. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fft/port.h"
#include "memory.h"
#include "program.h"
#include "threads.h"

/* One routine: the port's C for it, its address, its words and how many times each
 * ran. */
typedef struct routine {
    const char* name;
    uint32_t (*twin)(uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t address;
    uint32_t count;
    const uint32_t* words;
    uint32_t* hits;
} routine_t;

#include "twin_code.h"

enum { ROUTINES = sizeof routines / sizeof *routines };

/* PSY-Z's GTE. */
unsigned Psyz_GteDataRead(unsigned reg);
void Psyz_GteDataWrite(unsigned reg, unsigned value);
unsigned Psyz_GteCtrlRead(unsigned reg);
void Psyz_GteCtrlWrite(unsigned reg, unsigned value);
void Psyz_GteCommand(unsigned command);

#define RAM     ((uint8_t*)RAM_ADDR)
#define RAM_END (RAM_ADDR + RAM_BYTES)
/* Where the tests put their data, clear of the globals they set, and the
 * interpreter's stack, of which a routine uses STACK_BYTES. */
#define ARENA       0x80180000u
#define STACK       0x801f8000u
#define STACK_BYTES 64u
/* A return address no routine can jump to by itself. */
#define RETURN 0xdead0000u

static int differences;
static unsigned runs;

static void differs(const char* name, const char* what) {
    printf("twin test: %s differs in %s, run %u\n", name, what, runs);
    if (++differences == 20) {
        printf("twin test: 20 differences, and it stops\n");
        exit(1);
    }
}

static uint32_t seed = 1;

static uint32_t any(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static uint32_t below(uint32_t limit) {
    return any() % limit;
}

/* A number in [-limit, limit). */
static int32_t around(int32_t limit) {
    return (int32_t)below(2 * limit) - limit;
}

static void fill(uint32_t address, uint32_t bytes) {
    uint32_t offset;
    for (offset = 0; offset < bytes; offset += 4) {
        *(uint32_t*)(uintptr_t)(address + offset) = any();
    }
}

/* ---- the interpreter ---- */

static uint32_t reg[32], hi, lo;
/* The registers the routine starts with, random but for its arguments. */
static uint32_t entered[32];
static const char* running;
/* What a routine calls, at address: it leaves its result in reg[2]. */
static void (*called)(uint32_t address);
/* Whether the routine goes on as another thread, with its registers. */
static int switches;

static void stops(const char* what, uint32_t pc) {
    printf("twin test: %s: %s at 0x%08x\n", running, what, pc);
    exit(1);
}

static void* at(uint32_t address, uint32_t bytes, uint32_t pc) {
    if (address % bytes != 0) {
        stops("an unaligned access", pc);
    }
    if (!(address >= 0x80000000u && address < RAM_END) && !(address >= 0x1f800000u && address < 0x1f800400u)) {
        stops("an access outside the RAM and the scratchpad", pc);
    }
    return (void*)(uintptr_t)address;
}

static uint32_t added(int32_t a, int32_t b, uint32_t pc) {
    int64_t sum = (int64_t)a + b;
    if (sum != (int32_t)sum) {
        stops("an add that overflows", pc);
    }
    return sum;
}

/* Runs routine's words with four arguments; returns $v0. */
static uint32_t interpret(routine_t* routine, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    uint32_t pc = routine->address, next = pc + 4;
    uint32_t loaded = 0; /* the register the previous instruction loads */
    int i;

    running = routine->name;
    for (i = 1; i < 32; i++) {
        reg[i] = any();
    }
    reg[0] = 0, reg[4] = a0, reg[5] = a1, reg[6] = a2, reg[7] = a3, reg[29] = STACK, reg[31] = RETURN;
    memcpy(entered, reg, sizeof entered);
    while (pc != RETURN) {
        uint32_t index = (pc - routine->address) / 4, word, op, rs, rt, rd, shift, function, target = next + 4;
        uint32_t previous = loaded;
        int reads_rs = 1, reads_rt = 0;
        int32_t immediate;
        int64_t product;

        if (pc < routine->address || index >= routine->count) {
            if (called == NULL) {
                stops("a jump out of the routine", pc);
            }
            called(pc);
            /* What a call may change. */
            for (i = 1; i < 26; i++) {
                if (i != 2 && (i < 16 || i > 23)) {
                    reg[i] = any();
                }
            }
            pc = reg[31];
            next = pc + 4;
            continue;
        }
        word = routine->words[index];
        routine->hits[index]++;
        op = word >> 26, rs = word >> 21 & 31, rt = word >> 16 & 31, rd = word >> 11 & 31, shift = word >> 6 & 31;
        function = word & 63;
        immediate = (int16_t)word;
        loaded = 0;

        /* A load's register is not there yet in the next instruction. */
        if (op == 0) {
            reads_rs = function > 3;
            reads_rt = function != 8 && function != 9 && word != 0;
        } else if (op == 2 || op == 3 || op == 15) {
            reads_rs = 0;
        } else if (op == 4 || op == 5 || op == 40 || op == 41 || op == 43) {
            reads_rt = 1;
        } else if (op == 18) {
            reads_rs = 0;
            reads_rt = !(word & 0x2000000) && (rs == 4 || rs == 6);
        }
        if (previous != 0 && ((reads_rs && rs == previous) || (reads_rt && rt == previous))) {
            stops("a register read in its load's delay slot", pc);
        }

        switch (op) {
        case 0:
            switch (function) {
            case 0: /* sll */
                reg[rd] = reg[rt] << shift;
                break;
            case 2: /* srl */
                reg[rd] = reg[rt] >> shift;
                break;
            case 3: /* sra */
                reg[rd] = (int32_t)reg[rt] >> shift;
                break;
            case 4: /* sllv */
                reg[rd] = reg[rt] << (reg[rs] & 31);
                break;
            case 6: /* srlv */
                reg[rd] = reg[rt] >> (reg[rs] & 31);
                break;
            case 8: /* jr */
                target = reg[rs];
                break;
            case 9: /* jalr */
                target = reg[rs];
                reg[rd] = pc + 8;
                break;
            case 16: /* mfhi */
                reg[rd] = hi;
                break;
            case 18: /* mflo */
                reg[rd] = lo;
                break;
            case 24: /* mult */
                product = (int64_t)(int32_t)reg[rs] * (int32_t)reg[rt];
                lo = product, hi = (uint64_t)product >> 32;
                break;
            case 25: /* multu */
                product = (uint64_t)reg[rs] * reg[rt];
                lo = product, hi = (uint64_t)product >> 32;
                break;
            case 32: /* add */
                reg[rd] = added(reg[rs], reg[rt], pc);
                break;
            case 33: /* addu */
                reg[rd] = reg[rs] + reg[rt];
                break;
            case 34: /* sub */
                product = (int64_t)(int32_t)reg[rs] - (int32_t)reg[rt];
                if (product != (int32_t)product) {
                    stops("a sub that overflows", pc);
                }
                reg[rd] = product;
                break;
            case 35: /* subu */
                reg[rd] = reg[rs] - reg[rt];
                break;
            case 36: /* and */
                reg[rd] = reg[rs] & reg[rt];
                break;
            case 37: /* or */
                reg[rd] = reg[rs] | reg[rt];
                break;
            case 38: /* xor */
                reg[rd] = reg[rs] ^ reg[rt];
                break;
            case 39: /* nor */
                reg[rd] = ~(reg[rs] | reg[rt]);
                break;
            case 42: /* slt */
                reg[rd] = (int32_t)reg[rs] < (int32_t)reg[rt];
                break;
            case 43: /* sltu */
                reg[rd] = reg[rs] < reg[rt];
                break;
            default:
                stops("an instruction the interpreter lacks", pc);
            }
            break;
        case 1: /* bltz, bgez */
            if (rt > 1) {
                stops("an instruction the interpreter lacks", pc);
            }
            if (((int32_t)reg[rs] < 0) == (rt == 0)) {
                target = next + immediate * 4;
            }
            break;
        case 3: /* jal */
            reg[31] = pc + 8;
            /* fallthrough */
        case 2: /* j */
            target = (next & 0xf0000000u) | (word & 0x3ffffff) << 2;
            break;
        case 4: /* beq */
            if (reg[rs] == reg[rt]) {
                target = next + immediate * 4;
            }
            break;
        case 5: /* bne */
            if (reg[rs] != reg[rt]) {
                target = next + immediate * 4;
            }
            break;
        case 8: /* addi */
            reg[rt] = added(reg[rs], immediate, pc);
            break;
        case 9: /* addiu */
            reg[rt] = reg[rs] + immediate;
            break;
        case 10: /* slti */
            reg[rt] = (int32_t)reg[rs] < immediate;
            break;
        case 11: /* sltiu */
            reg[rt] = reg[rs] < (uint32_t)immediate;
            break;
        case 12: /* andi */
            reg[rt] = reg[rs] & (word & 0xffff);
            break;
        case 13: /* ori */
            reg[rt] = reg[rs] | (word & 0xffff);
            break;
        case 15: /* lui */
            reg[rt] = word << 16;
            break;
        case 18:
            if (word & 0x2000000) { /* a GTE command */
                Psyz_GteCommand(word & 0x1ffffff);
            } else if (rs == 0) { /* mfc2 */
                reg[rt] = Psyz_GteDataRead(rd);
                loaded = rt;
            } else if (rs == 2) { /* cfc2 */
                reg[rt] = Psyz_GteCtrlRead(rd);
                loaded = rt;
            } else if (rs == 4) { /* mtc2 */
                Psyz_GteDataWrite(rd, reg[rt]);
            } else if (rs == 6) { /* ctc2 */
                Psyz_GteCtrlWrite(rd, reg[rt]);
            } else {
                stops("an instruction the interpreter lacks", pc);
            }
            break;
        case 32: /* lb */
            reg[rt] = *(int8_t*)at(reg[rs] + immediate, 1, pc);
            loaded = rt;
            break;
        case 33: /* lh */
            reg[rt] = *(int16_t*)at(reg[rs] + immediate, 2, pc);
            loaded = rt;
            break;
        case 35: /* lw */
            reg[rt] = *(uint32_t*)at(reg[rs] + immediate, 4, pc);
            loaded = rt;
            break;
        case 36: /* lbu */
            reg[rt] = *(uint8_t*)at(reg[rs] + immediate, 1, pc);
            loaded = rt;
            break;
        case 37: /* lhu */
            reg[rt] = *(uint16_t*)at(reg[rs] + immediate, 2, pc);
            loaded = rt;
            break;
        case 40: /* sb */
            *(uint8_t*)at(reg[rs] + immediate, 1, pc) = reg[rt];
            break;
        case 41: /* sh */
            *(uint16_t*)at(reg[rs] + immediate, 2, pc) = reg[rt];
            break;
        case 43: /* sw */
            *(uint32_t*)at(reg[rs] + immediate, 4, pc) = reg[rt];
            break;
        case 50: /* lwc2 */
            Psyz_GteDataWrite(rt, *(uint32_t*)at(reg[rs] + immediate, 4, pc));
            break;
        case 58: /* swc2 */
            *(uint32_t*)at(reg[rs] + immediate, 4, pc) = Psyz_GteDataRead(rt);
            break;
        default:
            stops("an instruction the interpreter lacks", pc);
        }
        reg[0] = 0;
        pc = next;
        next = target;
    }
    for (i = 16; i < 32 && !switches; i++) {
        if (i != 24 && i != 25 && i != 26 && i != 27 && reg[i] != entered[i]) {
            stops("a callee-saved register not restored", pc);
        }
    }
    return reg[2];
}

/* ---- the comparison ---- */

static uint8_t before[RAM_BYTES], original[RAM_BYTES];

static routine_t* find(const char* name) {
    int i;
    for (i = 0; i < ROUTINES; i++) {
        if (strcmp(routines[i].name, name) == 0) {
            return &routines[i];
        }
    }
    printf("twin test: twin_code.h has no %s\n", name);
    exit(1);
}

/* The GTE's registers: the data registers a program can set and read back,
 * all but SXYP, which pushes, and the conversions from 28 up, then the
 * control registers. */
enum { GTE_REGISTERS = 28, GTE_SXYP = 15, GTE_CONTROL = 32, GTE_ALL = GTE_REGISTERS + GTE_CONTROL };

static void read_gte(uint32_t* values) {
    int i;
    for (i = 0; i < GTE_REGISTERS; i++) {
        values[i] = i == GTE_SXYP ? 0 : Psyz_GteDataRead(i);
    }
    for (i = 0; i < GTE_CONTROL; i++) {
        values[GTE_REGISTERS + i] = Psyz_GteCtrlRead(i);
    }
}

static void write_gte(const uint32_t* values) {
    int i;
    for (i = 0; i < GTE_REGISTERS; i++) {
        if (i != GTE_SXYP) {
            Psyz_GteDataWrite(i, values[i]);
        }
    }
    for (i = 0; i < GTE_CONTROL; i++) {
        Psyz_GteCtrlWrite(i, values[GTE_REGISTERS + i]);
    }
}

/* Runs the routine name and the port's with the same arguments over the same
 * RAM and GTE, and leaves the RAM as it was. Their results must agree too
 * when result is set. */
static void compare_all(const char* name, int result, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    routine_t* routine = find(name);
    uint32_t gte_before[GTE_ALL], gte_original[GTE_ALL], gte_twin[GTE_ALL], returned;

    runs++;
    memcpy(before, RAM, RAM_BYTES);
    read_gte(gte_before);
    returned = interpret(routine, a0, a1, a2, a3);
    memset((void*)(uintptr_t)(STACK - STACK_BYTES), 0, STACK_BYTES);
    memcpy(original, RAM, RAM_BYTES);
    read_gte(gte_original);

    memcpy(RAM, before, RAM_BYTES);
    write_gte(gte_before);
    if (routine->twin(a0, a1, a2, a3) != returned && result) {
        differs(name, "its result");
    }
    memset((void*)(uintptr_t)(STACK - STACK_BYTES), 0, STACK_BYTES);
    read_gte(gte_twin);
    if (memcmp(original, RAM, RAM_BYTES) != 0) {
        differs(name, "the RAM");
    }
    if (memcmp(gte_original, gte_twin, sizeof gte_twin) != 0) {
        differs(name, "the GTE");
    }
    memcpy(RAM, before, RAM_BYTES);
}

/* A routine that returns nothing. */
static void compare(const char* name, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    compare_all(name, 0, a0, a1, a2, a3);
}

/* One that returns a result. */
static void compare_result(const char* name, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    compare_all(name, 1, a0, a1, a2, a3);
}

/* ---- the 64-bit math ---- */

/* BATTLE's flag, whose name a function of WORLD's binds to WORLD's. */
#define LABEL_(prefix, name) #prefix name
#define LABEL(prefix, name)  LABEL_(prefix, name)
extern int32_t battle_overflow __asm__(LABEL(__USER_LABEL_PREFIX__, "battle.g_camera_cross_product_overflow"));
extern int32_t g_world_camera_cross_product_overflow;

/* A number with the edges and the small ones often. */
static int32_t number(void) {
    static const int32_t edges[] = { 0, 1, -1, 2, -2, 0x7fffffff, -0x7fffffff - 1, 0x10000, -0x10000, 4096, -4096 };
    switch (below(5)) {
    case 0:
        return edges[below(sizeof edges / sizeof *edges)];
    case 1:
        return any();
    case 2:
        return (int16_t)any();
    case 3:
        return (int32_t)any() >> below(32);
    default:
        return around(100);
    }
}

/* Compares a routine's result and its overflow flag, and not the RAM, which
 * it checks over all the runs. */
static void compare_math(const char* name, int32_t* overflow, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    routine_t* routine = find(name);
    uint32_t result;
    int32_t flag;

    runs++;
    *overflow = 0;
    result = interpret(routine, a, b, c, d);
    flag = *overflow;
    *overflow = 0;
    if (routine->twin(a, b, c, d) != result) {
        differs(name, "its result");
    }
    if (*overflow != flag) {
        differs(name, "its overflow flag");
    }
    *overflow = 0;
}

static void test_math(int count) {
    battle_overflow = g_world_camera_cross_product_overflow = 0;
    memcpy(before, RAM, RAM_BYTES);
    while (count-- > 0) {
        int32_t a = number(), b = number(), c = number(), d = number();
        compare_math("battle_util_cross_product_q12", &battle_overflow, a, b, c, d);
        compare_math("world_util_cross_product_q12", &g_world_camera_cross_product_overflow, a, b, c, d);
        compare_math("battle_util_mul_div_s64", &battle_overflow, a, b, c, d);
        compare_math("world_util_mul_div_s64", &g_world_camera_cross_product_overflow, a, b, c, d);
    }
    if (memcmp(before, RAM, RAM_BYTES) != 0) {
        differs("the 64-bit math", "the RAM");
    }
}

/* ---- the clears and the glyphs ---- */

static void test_clears(int count) {
    while (count-- > 0) {
        uint32_t buffer = ARENA + 16 + 2 * below(64), bytes = below(300); /* at an odd address the original traps */
        fill(ARENA, 1024);
        compare("battle_menu_clear_render_buffer", buffer, bytes, 0, 0);
        compare("world_menu_clear_render_buffer", buffer, bytes, 0, 0);
    }
}

/* A glyph's place or a pen, as the game's world_glyph_blit_t. */
typedef struct blit {
    uint16_t x, y, w, h;
    int32_t stride;
    uint32_t color;
} blit_t;

extern int32_t g_battle_text_substitution_value_27, g_battle_text_substitution_value_28;
extern int32_t g_world_text_glyph_first_row, g_world_text_glyph_row_limit;

static void test_font_glyphs(int count) {
    uint32_t glyph = ARENA, image = ARENA + 0x1000, origin = ARENA + 0x800;
    while (count-- > 0) {
        blit_t* pen = (blit_t*)(uintptr_t)origin;
        uint32_t color = below(4) ? below(13) : (uint32_t)(int16_t)any();
        int first_row = 0, row_limit = 14;

        fill(ARENA, 0x8000);
        pen->x = below(100), pen->y = below(60);
        pen->stride = below(256) | (below(2) ? any() << 16 : 0); /* its low half is all it reads */
        if (below(2)) {
            first_row = below(18), row_limit = below(18);
            first_row -= 2, row_limit -= 2;
        }
        g_battle_text_substitution_value_27 = g_world_text_glyph_first_row = first_row;
        g_battle_text_substitution_value_28 = g_world_text_glyph_row_limit = row_limit;
        compare("battle_text_render_glyph_to_4bpp_image", glyph + below(64), image + below(4), origin, color);
        compare("world_text_blit_font_glyph_to_4bpp", glyph + below(64), image + below(4), origin, color);
    }
}

static void test_blits(int count) {
    uint32_t source = ARENA, image = ARENA + 0x8000, glyph = ARENA + 0x10000, position = glyph + sizeof(blit_t);
    while (count-- > 0) {
        blit_t *from = (blit_t*)(uintptr_t)glyph, *to = (blit_t*)(uintptr_t)position;
        uint32_t offset;

        /* Transparent pixels, and zero words, which it skips whole. */
        fill(ARENA, 0x10000);
        for (offset = 0; offset < 0x8000; offset += 4) {
            uint32_t* word = (uint32_t*)(uintptr_t)(source + offset);
            *word = below(3) == 0 ? 0 : below(2) ? *word & any() : *word;
        }
        from->x = below(120), from->y = below(40), from->w = 1 + below(60), from->h = 1 + below(20);
        from->stride = below(3) ? 8 * (1 + below(32)) : 1 + below(256);
        to->x = below(8) ? below(100) : 246 + below(20), to->y = below(40); /* on both sides of 256 */
        to->stride = below(3) ? 8 * (1 + below(32)) : 1 + below(256);
        to->color = below(2) ? 0x11111111u * below(16) : any();
        compare("text_blit_glyph", source + below(4), image + below(4), glyph, position);
        compare("world_text_blit_glyph", source + below(4), image + below(4), glyph, position);
    }
}

/* ---- the map's polygons ---- */

extern uint32_t g_battle_map_part_textured_triangle_positions, g_battle_map_part_textured_quad_positions;
extern uint32_t g_battle_map_part_untextured_triangle_positions, g_battle_map_part_untextured_quad_positions;
extern uint32_t g_battle_map_part_textured_triangle_normals, g_battle_map_part_textured_quad_normals;
extern int32_t g_battle_map_part_textured_triangle_count, g_battle_map_part_textured_quad_count;
extern int32_t g_battle_map_part_untextured_triangle_count, g_battle_map_part_untextured_quad_count;
extern uint32_t g_battle_map_untextured_polygon_color, g_battle_map_untextured_otz_mask;
extern uint32_t g_battle_map_untextured_fixed_ot_index;

enum { MAP_POLYGONS = 12, MAP_DEPTHS = 384 };
#define MAP_POSITIONS  ARENA
#define MAP_NORMALS    (ARENA + 0x8000)
#define MAP_PRIMITIVES (ARENA + 0x10000)
#define MAP_OTAG       (ARENA + 0x20000)

/* The GTE's control registers, two matrix elements to one where the PS1
 * packs them. */
enum {
    GTE_ROTATION = 0,
    GTE_TRANSLATION = 5,
    GTE_LIGHT = 8,
    GTE_BACK_COLOR = 13,
    GTE_LIGHT_COLOR = 16,
    GTE_ZSF3 = 29,
    GTE_ZSF4 = 30
};

static uint32_t pair(int32_t low, int32_t high) {
    return (uint16_t)low | (uint32_t)(uint16_t)high << 16;
}

/* A camera near the identity, the identity itself when asked, or any at
 * all, and any lights. */
static void set_map_gte(int identity) {
    int i;
    for (i = 0; i < 5; i++) {
        Psyz_GteCtrlWrite(GTE_ROTATION + i, any());
        Psyz_GteCtrlWrite(GTE_LIGHT + i, any());
        Psyz_GteCtrlWrite(GTE_LIGHT_COLOR + i, any());
    }
    if (identity || below(4)) {
        int32_t one = identity ? 4096 : 4095 + below(3), lean = identity ? 0 : around(200);
        Psyz_GteCtrlWrite(GTE_ROTATION + 0, pair(one, lean));
        Psyz_GteCtrlWrite(GTE_ROTATION + 1, pair(0, -lean));
        Psyz_GteCtrlWrite(GTE_ROTATION + 2, pair(identity || below(6) ? one : -one, 0));
        Psyz_GteCtrlWrite(GTE_ROTATION + 3, 0);
        Psyz_GteCtrlWrite(GTE_ROTATION + 4, one);
    }
    for (i = 0; i < 3; i++) {
        Psyz_GteCtrlWrite(GTE_TRANSLATION + i,
            identity       ? 0
                : below(3) ? around(50)
                           : (int32_t)any() >> (8 + below(20)));
        Psyz_GteCtrlWrite(GTE_BACK_COLOR + i, below(4096));
    }
    Psyz_GteCtrlWrite(GTE_ZSF3, below(5) ? 0x155 : below(4096));
    Psyz_GteCtrlWrite(GTE_ZSF4, below(5) ? 0x100 : below(4096));
    for (i = 0; i < GTE_REGISTERS; i++) {
        if (i != GTE_SXYP) {
            Psyz_GteDataWrite(i, any());
        }
    }
}

/* A coordinate on one side of an edge of the screen, 0 to last: just past
 * it or just within, or further out. */
static int32_t beside_edge(uint32_t side, int32_t last) {
    int32_t out = below(2) * below(50);
    switch (side) {
    case 0:
        return -1 - out;
    case 1:
        return -out;
    case 2:
        return last + out;
    default:
        return last + 1 + out;
    }
}

/* Triangles or quads of vertices near each other, or beside an edge of the
 * screen and at the depth the originals stop at when asked, with the flags each kind of polygon reads in its second
 * vertex's spare halfword, and their normals. */
static void fill_map_part(int edges) {
    int16_t *vertex = (int16_t*)(uintptr_t)MAP_POSITIONS, *normal = (int16_t*)(uintptr_t)MAP_NORMALS;
    int x = 0, y = 0, z = 0, side = 0, corners = 3 + below(2), i;

    for (i = 0; i < 4 * MAP_POLYGONS; i++, vertex += 4, normal += 4) {
        int spread = below(3) ? 60 : 1000;
        if (i % corners == 0) {
            x = around(400) + 320, y = around(300) + 240, side = below(8);
            z = edges && below(2) ? 1536 : around(850) + 800; /* about slot 384 */
        }
        vertex[0] = x + around(spread), vertex[1] = y + around(spread), vertex[2] = z + around(100);
        if (edges && side < 4) {
            vertex[0] = beside_edge(side, 639);
        } else if (edges) {
            vertex[1] = beside_edge(side - 4, 479);
        }
        vertex[3] = below(4) == 0 ? any() : below(6) ? any() & 3 : (any() & any() & any()) | (any() & 3);
        normal[0] = (int16_t)any() >> 3, normal[1] = (int16_t)any() >> 3, normal[2] = (int16_t)any() >> 3;
    }
}

/* A camera yaw, often beside a multiple of a sixteenth of a turn; what the
 * originals trap on, 0x80000000 and the last of the positive ones, aside. */
static uint32_t yaw(void) {
    uint32_t angle = below(3) == 0 ? any() : below(2) ? below(4096) : 256 * below(16) + below(3) - 1;
    return angle == 0x80000000u || (angle >= 0x7ffffe00u && angle < 0x80000000u) ? 0 : angle;
}

static unsigned map_polygons, map_linked;

/* Counts the polygons the twin links: compare leaves its RAM in original,
 * which the twin's equals. */
static void compare_map(const char* name, uint32_t angle, uint32_t primitive_bytes, uint32_t count) {
    uint32_t i, place = MAP_PRIMITIVES - 0x80000000u;
    compare(name, MAP_OTAG, MAP_PRIMITIVES, angle, any());
    for (i = 0; i < count; i++, place += primitive_bytes) {
        map_polygons++;
        map_linked += memcmp(original + place, before + place, 3) != 0;
    }
}

static void test_map(int count) {
    while (count-- > 0) {
        uint32_t polygons = below(MAP_POLYGONS), angle = yaw();
        int edges = below(3) == 0;

        fill(MAP_PRIMITIVES, 0x1000);
        fill(MAP_OTAG, 4 * MAP_DEPTHS);
        fill_map_part(edges);
        set_map_gte(edges);
        g_battle_map_part_textured_triangle_positions = g_battle_map_part_textured_quad_positions = MAP_POSITIONS;
        g_battle_map_part_untextured_triangle_positions = g_battle_map_part_untextured_quad_positions = MAP_POSITIONS;
        g_battle_map_part_textured_triangle_normals = g_battle_map_part_textured_quad_normals = MAP_NORMALS;
        g_battle_map_part_textured_triangle_count = g_battle_map_part_textured_quad_count = polygons;
        g_battle_map_part_untextured_triangle_count = g_battle_map_part_untextured_quad_count = polygons;
        g_battle_map_untextured_polygon_color = any();
        /* The game's two settings: one slot for all, or each its own. */
        g_battle_map_untextured_otz_mask = below(2) ? 0xffffffffu : 0;
        g_battle_map_untextured_fixed_ot_index = g_battle_map_untextured_otz_mask ? 0 : below(MAP_DEPTHS);
        compare_map("battle_map_queue_textured_triangles", angle, 40, polygons);
        compare_map("battle_map_queue_textured_quads", angle, 52, polygons);
        compare_map("battle_map_queue_untextured_triangles", angle, 20, polygons);
        compare_map("battle_map_queue_untextured_quads", angle, 24, polygons);
    }
}

/* ---- the GTE operations ---- */

enum { GTE_SCREEN = 24, GTE_SCREEN_LAST = 28 };

/* Whether routine is one of gte_operations.c's. */
static int is_gte_operation(const routine_t* routine) {
    return strncmp(routine->name, "test_gte_", 9) == 0;
}

/* Each runs over registers of its own, with its operands at any of the words
 * of a small part of the arena, which may lie over each other. */
static void test_gte_operations(int count) {
    int i, j;
    while (count-- > 0) {
        fill(ARENA, 0x200);
        for (i = 0; i < ROUTINES; i++) {
            if (!is_gte_operation(&routines[i])) {
                continue;
            }
            set_map_gte(0);
            for (j = GTE_SCREEN; j <= GTE_SCREEN_LAST; j++) {
                Psyz_GteCtrlWrite(j, below(2) ? any() : below(0x400));
            }
            compare(routines[i].name, ARENA + 4 * below(64), ARENA + 4 * below(64), ARENA + 4 * below(64), any());
        }
    }
}

/* ---- the threads ---- */

/* A slot of g_threads (include/fft/thread.h): its size, its parts and how
 * many BATTLE and WORLD have. */
enum {
    SLOT_BYTES = 0x400,
    SLOT_REGISTERS = 0x10,
    SLOT_STACK = 0x3c,
    SLOT_CODE = 0x44,
    SLOT_RUNNING = 0x48,
    SLOT_TOP = 0x3f0,
    SLOTS_MAX = 17
};

/* The registers a slot saves, in order. */
static const int slot_registers[] = { 16, 17, 18, 19, 20, 21, 22, 23, 26, 27, 28, 29, 30, 31 };

/* A module's threads: its two routines, its slots and its globals. */
typedef struct scheduler {
    const char *yield, *call;
    int slots;
    uint8_t* contexts;
    uint32_t* threads;
    int32_t* current;
    uint32_t* target;
} scheduler_t;

#define GLOBAL(type, module, name)                                                                                     \
    extern type module##_##name[] __asm__(LABEL(__USER_LABEL_PREFIX__, #module "." #name))
GLOBAL(uint8_t, battle, g_thread_contexts);
GLOBAL(uint32_t, battle, g_threads);
GLOBAL(int32_t, battle, g_thread_current_id);
GLOBAL(uint32_t, battle, g_thread_call_target);
GLOBAL(uint8_t, world, g_thread_contexts);
GLOBAL(uint32_t, world, g_threads);
GLOBAL(int32_t, world, g_thread_current_id);
GLOBAL(uint32_t, world, g_thread_call_target);

static const scheduler_t schedulers[] = {
    { "battle.thread_yield", "battle.thread_call_on_main_stack", 16, battle_g_thread_contexts, battle_g_threads,
        battle_g_thread_current_id, battle_g_thread_call_target },
    { "world.thread_yield", "world.thread_call_on_main_stack", 17, world_g_thread_contexts, world_g_threads,
        world_g_thread_current_id, world_g_thread_call_target },
};
static const scheduler_t* scheduler;

static uint32_t* slot_word(int slot, uint32_t offset) {
    return (uint32_t*)(scheduler->contexts + slot * SLOT_BYTES + offset);
}

/* The thread each slot has, by the order they started in; what a thread
 * finds in its slot's place tells whether it is still the slot's. */
static unsigned thread_of[SLOTS_MAX], threads_started, thread_switches, threads_again;
/* Whether the slot's thread next runs from the start of its code. */
static int starts[SLOTS_MAX];

static void start_thread(int slot, void (*code)(void)) {
    *slot_word(slot, SLOT_STACK) = (uint32_t)(uintptr_t)slot_word(slot, SLOT_TOP);
    *slot_word(slot, SLOT_CODE) = (uint32_t)(uintptr_t)code;
    *slot_word(slot, SLOT_RUNNING) = any() | 1;
    thread_of[slot] = ++threads_started;
    starts[slot] = 1;
}

/* As thread_reset_scheduler leaves the slots; what follows the last one would
 * read as a slot that runs. */
static void reset_threads(const scheduler_t* module) {
    scheduler = module;
    memset(module->contexts, 0, module->slots * SLOT_BYTES);
    *slot_word(module->slots, SLOT_RUNNING) = 1;
    *module->threads = (uint32_t)(uintptr_t)module->contexts;
    *module->current = 0;
    *slot_word(0, SLOT_RUNNING) = 1;
    memset(thread_of, 0, sizeof thread_of);
    memset(starts, 0, sizeof starts);
}

/* The slot the last switch goes on with, and what its hook, which both the
 * words and the twin call, saw. */
static int next_slot, hooks, hook_slot;

static void hook(void) {
    hooks++;
    hook_slot = *scheduler->current;
}

static void hook_called(uint32_t address) {
    (void)address;
    hook();
}

/* The twins' hooks, in the place of the game's. */
void battle_script_route_event_input(void) {
    hook();
}

void world_script_update_event_input_state(void) {
    hook();
}

/* Where slot's thread goes on, or starts: it must be the one the words said. */
static void goes_on(int slot, unsigned thread, int start) {
    if (*scheduler->current != slot || next_slot != slot || thread_of[slot] != thread) {
        differs(scheduler->yield, "the thread it goes on with");
    }
    if (starts[slot] != start) {
        differs(scheduler->yield, start ? "a thread that starts again" : "a thread that does not start again");
    }
    starts[slot] = 0;
    if (hooks != 1 || hook_slot != slot) {
        differs(scheduler->yield, "its hook");
    }
}

/* Runs slot's thread_yield: the words, with the slots as they are, then the
 * twin, which goes on with another thread and comes back. */
static void yield(int slot, unsigned thread) {
    static uint8_t slots[SLOTS_MAX * SLOT_BYTES];
    size_t bytes = scheduler->slots * SLOT_BYTES;
    int i;

    runs++;
    thread_switches++;
    memcpy(slots, scheduler->contexts, bytes);
    for (i = 0; i < scheduler->slots; i++) {
        *slot_word(i, SLOT_CODE) = RETURN;
    }
    hooks = 0, called = hook_called, switches = 1;
    interpret(find(scheduler->yield), any(), any(), any(), any());
    called = NULL, switches = 0;
    next_slot = *scheduler->current;
    if (hooks != 1 || hook_slot != next_slot) {
        differs(scheduler->yield, "the hook of its words");
    }
    for (i = 0; i < (int)(sizeof slot_registers / sizeof *slot_registers); i++) {
        if (*slot_word(slot, SLOT_REGISTERS + 4 * i) != entered[slot_registers[i]]
            || *slot_word(next_slot, SLOT_REGISTERS + 4 * i) != reg[slot_registers[i]]) {
            differs(scheduler->yield, "the registers of its words");
        }
    }
    memcpy(scheduler->contexts, slots, bytes);
    *scheduler->current = slot;

    hooks = 0;
    find(scheduler->yield)->twin(0, 0, 0, 0);
    goes_on(slot, thread, 0);
}

/* A frame of the stack at 16 bytes, as GCC's code expects it. */
static int __attribute__((noinline)) aligned(void) {
    char __attribute__((aligned(16))) bytes[16];
    __asm__("" : : "r"(bytes) : "memory");
    return (uintptr_t)bytes % 16 == 0;
}

/* Yields with depth frames on the stack, each as the thread left it. */
static void __attribute__((noinline)) yield_deep(int depth, int slot, unsigned thread) {
    volatile uint32_t frame[256];
    uint32_t first = any(), i;
    for (i = 0; i < 256; i++) {
        frame[i] = first + i;
    }
    if (depth > 0) {
        yield_deep(depth - 1, slot, thread);
    } else {
        yield(slot, thread);
    }
    for (i = 0; i < 256; i++) {
        if (frame[i] != first + i) {
            differs(scheduler->yield, "a thread's stack");
            return;
        }
    }
}

static uint32_t call_arguments[4], call_result;

static uint32_t call_target(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    call_arguments[0] = a0, call_arguments[1] = a1, call_arguments[2] = a2, call_arguments[3] = a3;
    return call_result;
}

static void target_called(uint32_t address) {
    if (address != *scheduler->target) {
        differs(scheduler->call, "what its words call");
    }
    reg[2] = call_target(reg[4], reg[5], reg[6], reg[7]);
}

/* Calls g_thread_call_target through the words, with the main loop's saved
 * stack in the interpreter's, and through the twin. */
static void call_on_main_stack(void) {
    routine_t* routine = find(scheduler->call);
    uint32_t arguments[4], result, main_stack = *slot_word(0, SLOT_STACK);
    int i;

    runs++;
    for (i = 0; i < 4; i++) {
        arguments[i] = any();
    }
    for (i = 0; i < 2; i++) {
        call_result = any();
        memset(call_arguments, 0, sizeof call_arguments);
        if (i == 0) {
            *scheduler->target = ARENA;
            *slot_word(0, SLOT_STACK) = STACK - 0x100;
            called = target_called;
            result = interpret(routine, arguments[0], arguments[1], arguments[2], arguments[3]);
            called = NULL;
            *slot_word(0, SLOT_STACK) = main_stack;
        } else {
            *scheduler->target = (uint32_t)(uintptr_t)call_target;
            result = routine->twin(arguments[0], arguments[1], arguments[2], arguments[3]);
        }
        if (result != call_result || memcmp(call_arguments, arguments, sizeof arguments) != 0) {
            differs(scheduler->call, "the arguments or the result");
        }
    }
}

/* A thread that never ends. */
static void runs_on(void) {
    int slot = *scheduler->current;
    unsigned thread = thread_of[slot];
    goes_on(slot, thread, 1);
    if (!aligned()) {
        differs(scheduler->yield, "a thread's stack: it is not aligned");
    }
    for (;;) {
        if (below(4) == 0) {
            call_on_main_stack();
        }
        yield_deep(below(20), slot, thread);
    }
}

/* One that ends, as with thread_exit_current. */
static void ends(void) {
    int slot = *scheduler->current;
    unsigned thread = thread_of[slot];
    goes_on(slot, thread, 1);
    yield_deep(below(20), slot, thread);
    *slot_word(slot, SLOT_RUNNING) = 0;
    yield(slot, thread);
    starts[slot] = 1; /* resumed, it returns */
}

/* One that returns after a yield, and so starts again. */
static void starts_again(void) {
    static unsigned last;
    int slot = *scheduler->current;
    unsigned thread = thread_of[slot];
    goes_on(slot, thread, 1);
    threads_again += thread == last;
    last = thread;
    yield(slot, thread);
    starts[slot] = 1;
}

static uint32_t __attribute__((noinline, aligned(64))) read_word(const volatile uint32_t* address) {
    return *address;
}

static uint32_t low_word;

/* One that reads through a null pointer, which memory.c's handler does on
 * the RAM. */
static void reads_low(void) {
    goes_on(1, thread_of[1], 1);
    low_word = read_word((const volatile uint32_t*)(uintptr_t)0x100);
    for (;;) {
        yield(1, thread_of[1]);
    }
}

/* The main loop: it starts, stops and resumes threads at random, and copies
 * a slot to put it back later, as the game does with the event's. */
static void test_threads(const scheduler_t* module, int count) {
    static void (*const codes[])(void) = { runs_on, ends, starts_again };
    uint8_t* copy = (uint8_t*)(uintptr_t)(ARENA + 0x1000);
    unsigned copied = 0;
    int i, copy_slot = 0, copy_starts = 0;

    reset_threads(module);
    for (i = 0; i < count; i++) {
        int slot = 1 + below(module->slots - 1);
        switch (below(6)) {
        case 0:
        case 1:
            start_thread(slot, codes[below(3)]);
            break;
        case 2:
            *slot_word(slot, SLOT_RUNNING) = 0;
            break;
        case 3:
            *slot_word(slot, SLOT_RUNNING) = thread_of[slot] != 0 ? any() | 1 : 0;
            break;
        case 4:
            if (copied == 0) {
                copy_slot = slot;
                copied = thread_of[slot];
                copy_starts = starts[slot];
                memcpy(copy, slot_word(slot, 0), SLOT_BYTES);
            } else if (below(20) == 0) {
                memcpy(slot_word(copy_slot, 0), copy, SLOT_BYTES);
                thread_of[copy_slot] = copied;
                starts[copy_slot] = copy_starts;
                *slot_word(copy_slot, SLOT_RUNNING) = 1;
                memset(copy, 0, SLOT_BYTES);
                copied = 0;
            }
            break;
        default:
            call_on_main_stack();
        }
        yield(0, 0);
    }
}

/* A fault on a thread's stack, in place of the program's. */
static void test_thread_fault(void) {
    uint32_t* low = (uint32_t*)(RAM + 0x100);
    port_memory_add_game_code((const void*)read_word, (const char*)read_word + 16);
    *low = any();
    reset_threads(&schedulers[0]);
    start_thread(1, reads_low);
    yield(0, 0);
    if (low_word != *low) {
        differs(scheduler->yield, "a word a thread reads through a null pointer");
    }
}

/* ---- the C functions that hold assembly ---- */

/* What reads a slot of the threads, wherever g_threads points, from the slot
 * before the first to the one past the last. */
static void test_thread_reads(int count) {
    static const char* const getters[] = {
        "battle_thread_get_current_parameter_1",
        "battle_thread_get_current_parameter_2",
        "battle_thread_get_current_parameter_3",
        "battle_thread_is_previous_running",
        "world_thread_get_current_parameter_1",
        "world_thread_get_current_parameter_2",
        "world_thread_get_current_parameter_3",
        "world_thread_is_previous_running",
    };
    while (count-- > 0) {
        int i;
        fill(ARENA, (SLOTS_MAX + 3) * SLOT_BYTES);
        for (i = 0; i < 2; i++) {
            *schedulers[i].threads = ARENA + SLOT_BYTES + 4 * below(SLOT_BYTES / 4);
            *schedulers[i].current = below(SLOTS_MAX + 1);
        }
        for (i = 0; i < (int)(sizeof getters / sizeof *getters); i++) {
            compare_result(getters[i], any(), any(), any(), any());
        }
        compare_result("battle_thread_is_running_asm", below(SLOTS_MAX + 1), any(), any(), any());
        compare_result("world_thread_is_running_asm", below(SLOTS_MAX + 1), any(), any(), any());
    }
}

static void test_copies(int count) {
    while (count-- > 0) {
        uint32_t to = ARENA + below(256), from = ARENA + below(256), bytes = 1 + (below(4) ? below(300) : 0);
        fill(ARENA, 1024);
        compare("battle.mem_copy_bytes_nonempty", to, from, bytes, any());
        compare("world.mem_copy_bytes_nonempty", to, from, bytes, any());
    }
}

/* Text whose bytes are often a delimiter or differ from one by a bit. */
static void test_texts(int count) {
    while (count-- > 0) {
        uint32_t text = ARENA + below(4), entry = below(3) ? below(30) : below(3), i;
        fill(ARENA, 1024);
        for (i = 0; i < 1024; i++) {
            if (below(4) == 0) {
                RAM[ARENA - RAM_ADDR + i] = below(3) ? 0xfe + below(2) : 0xfe ^ 1 << below(8);
            }
        }
        compare_result("battle.text_skip_to_entry", text, entry, any(), any());
        compare_result("world.text_skip_to_entry", text, entry, any(), any());
    }
}

/* ---- the reset ---- */

static int loops;
static uintptr_t loop_frame;
static void* program_thread;

/* Resets, and never returns. */
static void reset(void) {
    uint32_t stored = 0;
    find("main_restore_game_loop_stack_pointer")->twin((uint32_t)(uintptr_t)&stored, 0, 0, 0);
    differs("main_restore_game_loop_stack_pointer", "where it goes: it returned");
}

/* A frame deep in the game, from which it resets, or a thread it starts
 * does. */
static int __attribute__((noinline)) reset_from(int depth) {
    volatile char frame[512];
    frame[0] = depth;
    if (depth > 0) {
        return reset_from(depth - 1) + frame[0];
    }
    if (loops % 2 == 0) {
        reset_threads(&schedulers[loops / 2 % 2]);
        start_thread(3, reset);
        find(scheduler->yield)->twin(0, 0, 0, 0);
    }
    reset();
    return 0;
}

/* The game loop, which a reset starts again, in the place of the game's. */
void main_system_run_game_loop(void) {
    volatile char frame = 0;
    uintptr_t place = (uintptr_t)&frame;

    if (++loops > 1 && loop_frame != 0 && place != loop_frame) {
        differs("main_restore_game_loop_stack_pointer", "the stack it goes back to");
    }
    loop_frame = loops > 1 ? place : 0;
    if (port_thread_current() != program_thread) {
        differs("main_restore_game_loop_stack_pointer", "the thread it goes back to");
    }
    if (loops < 5) {
        reset_from(loops * 20);
    }
}

static void game_main(void) {
    uint32_t stored = 0;
    find("main_system_store_stack_pointer")->twin((uint32_t)(uintptr_t)&stored, 0, 0, 0);
    main_system_run_game_loop();
}

void (*const port_game_main)(void) = game_main;

static void test_reset(void) {
    program_thread = port_thread_current();
    port_run_game();
    if (loops != 5) {
        differs("main_restore_game_loop_stack_pointer", "the loops it starts");
    }
}

/* ---- what the tests cover ---- */

/* The routines whose twin does something else than their words, or nothing
 * to compare: those of the stack and of $gp, and the empty ones. */
static const char* const not_compared[] = {
    "battle.thread_get_current_global_pointer",
    "main_overlay_battle_entry_stub",
    "main_restore_game_loop_stack_pointer",
    "main_system_frame_hook",
    "main_system_store_stack_pointer",
    "wldcore_system_restore_previous_stack",
    "wldcore_system_switch_to_stack",
    "world.thread_get_current_global_pointer",
};

/* Each of these has a jump behind a jump, which nothing reaches. */
static const char* const with_dead_jump[] = {
    "battle_map_queue_textured_triangles",
    "battle_map_queue_textured_quads",
    "battle_map_queue_untextured_triangles",
    "battle_map_queue_untextured_quads",
};

static int listed(const char* name, const char* const* list, size_t count) {
    while (count-- > 0) {
        if (strcmp(list[count], name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Every routine runs whole, or is one not_compared lists. Returns how many
 * ran. */
static int check_coverage(void) {
    int ran = 0, i;
    for (i = 0; i < ROUTINES; i++) {
        const routine_t* routine = &routines[i];
        uint32_t missed = 0, j;
        uint32_t dead = listed(routine->name, with_dead_jump, sizeof with_dead_jump / sizeof *with_dead_jump) ? 2 : 0;

        if (listed(routine->name, not_compared, sizeof not_compared / sizeof *not_compared)) {
            continue;
        }
        for (j = 0; j < routine->count; j++) {
            missed += routine->hits[j] == 0;
        }
        if (missed != dead) {
            printf("twin test: %u of %s's %u instructions never ran, and %u cannot\n", missed, routine->name,
                routine->count, dead);
            differences++;
        }
        ran++;
    }
    return ran;
}

static int scale;

/* The tests, on the game's main thread, as the game's code runs. */
static int run_tests(void) {
    int compared, operations = 0, i;

    test_math(5000 * scale);
    test_clears(200 * scale);
    test_font_glyphs(400 * scale);
    test_blits(400 * scale);
    test_map(1000 * scale);
    test_gte_operations(100 * scale);
    test_thread_reads(100 * scale);
    test_copies(200 * scale);
    test_texts(200 * scale);
    test_threads(&schedulers[0], 1000 * scale);
    test_threads(&schedulers[1], 1000 * scale);
    test_thread_fault();
    test_reset();
    if (threads_again == 0) {
        differs("thread_yield", "code that returns: it did not start again");
    }
    compared = check_coverage();
    for (i = 0; i < ROUTINES; i++) {
        operations += is_gte_operation(&routines[i]);
    }
    if (differences != 0) {
        printf("twin test: %d differences\n", differences);
        return 1;
    }
    printf("twin test: passed: the PS1's code and the port's C agree on %d routines, %d of them GTE operations, over "
           "%u runs (%u map polygons, %u of them drawn; %u thread switches), and the reset goes back to the game "
           "loop\n",
        compared, operations, runs, map_polygons, map_linked, thread_switches);
    return 0;
}

int main(int argc, char** argv) {
    scale = argc > 1 ? atoi(argv[1]) : 1;
    if (argc > 2) {
        seed = strtoul(argv[2], NULL, 0);
    }
    if (scale < 1 || seed == 0) {
        fprintf(stderr, "usage: %s [SCALE [SEED]]\n", argv[0]);
        return 2;
    }
    if (!port_memory_init()) {
        return 2;
    }
    return port_thread_run_main(run_tests);
}
