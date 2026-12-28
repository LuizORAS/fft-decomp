/* The test of the port's C of what the PS1 runs in assembly: the C twins of
 * the routines, the C under PORT of the C functions that hold assembly, and
 * the GTE operations (gte_operations.c); of the divisions (divisions.c); and
 * of the C of the Psy-Q libraries the port compiles. The words of each (twin_code.h, which make build
 * EDITION=port writes from the PS1's build) run through a small interpreter
 * of the R3000, then the port's code runs, over the same RAM, GTE and
 * arguments, drawn at random. A call to another routine of the test runs its
 * words, a call to the port's function runs that on both sides, and a call
 * that needs the GPU or the console is recorded (--wrap), the same on both.
 * The RAM, the GTE's registers, the result and the recorded calls must agree,
 * and every instruction of a routine must have run, but a division's traps
 * and what unreachable lists. The interpreter also stops on what the PS1
 * would not do as written: a register read in the delay slot of its load, an
 * unaligned access, an add that traps, a callee-saved register not restored.
 * The GTE is PSY-Z's on both sides.
 *
 * The thread switches run as the game's threads do (threads.c): at each one
 * the routine's words say which thread goes on, and that one must, with its
 * stack as it left it. Last, the reset (reset.c) goes back to the game loop.
 *
 *   fft_twin_test [SCALE [SEED]]
 *
 * SCALE multiplies the runs. The last line starts "twin test: passed" when
 * all agree; the status is 1 when something differs. */

/* On Windows, mingw's stdio.h gives a C99 program a printf of its own, inside
 * this object, where the words' calls to printf (twin_code.h) would bind past
 * the link's --wrap; the C library's printf goes through it. */
#define __USE_MINGW_ANSI_STDIO 0
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fft/port.h"
#include "memory.h"
#include "program.h"
#include "threads.h"

/* A function of the port that takes up to twelve words, four in registers on
 * the PS1 and the rest on its stack. */
typedef uint32_t(PORT_GAME_CALL* native_t)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

/* A function a routine calls, at its address on the PS1: another routine of
 * the table (its index), or, when routine is -1, the port's function, which
 * both sides call. */
typedef struct callee {
    uint32_t address;
    int routine;
    native_t native;
    const char* name;
} callee_t;

/* One routine: the port's C for it, its address, its words, how many times
 * each ran, what it calls and its constant data, which its words read in the
 * RAM. A routine of words alone (twin NULL) runs where another's words call
 * it: the port's C for that one does its work. */
typedef struct routine {
    const char* name;
    uint32_t(PORT_GAME_CALL* twin)(uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t address;
    uint32_t count;
    const uint32_t* words;
    uint32_t* hits;
    const callee_t* calls;
    uint32_t call_count;
    uint32_t rodata_address;
    const uint8_t* rodata;
    uint32_t rodata_bytes;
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
 * interpreter's stack, of which a routine uses STACK_BYTES, with the words of
 * its caller's frame above it: the four its arguments in registers may be
 * stored to, and eight more arguments. */
#define ARENA          0x80180000u
#define STACK          0x801f8000u
#define STACK_BYTES    1024u
#define ARGUMENT_BYTES 48u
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
/* Coprocessor 0's status register, which InitGeom's words read and write. */
static uint32_t status;
/* The registers the routine starts with, random but for its arguments. */
static uint32_t entered[32];
static const char* running;
/* The side of a comparison that runs, whose calls the test records (below):
 * 0 the PS1's words, 1 the port's C, -1 none. */
static int recording = -1;
/* What a routine calls, at address: it leaves its result in reg[2]. */
static void (*called)(uint32_t address);
/* Whether the routine goes on as another thread, with its registers. */
static int switches;

static void stops(const char* what, uint32_t pc) {
    recording = -1;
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

/* What routine calls at address, or NULL. */
static const callee_t* callee_at(const routine_t* routine, uint32_t address) {
    uint32_t i;
    for (i = 0; i < routine->call_count; i++) {
        if (routine->calls[i].address == address) {
            return &routine->calls[i];
        }
    }
    return NULL;
}

/* Calls the port's function a routine calls, with its four arguments in
 * registers and eight from its stack. */
static uint32_t call_native(const callee_t* callee, uint32_t pc) {
    const uint32_t* stack = at(reg[29] + 16, 4, pc);
    return callee->native(
        reg[4], reg[5], reg[6], reg[7], stack[0], stack[1], stack[2], stack[3], stack[4], stack[5], stack[6], stack[7]);
}

enum { CALLS_DEEP = 8 };

/* Runs routine's words with four arguments; returns $v0. A call to another
 * routine of the table runs that one's words, a call to the port's function
 * that function, and a hook, when one is set, any other call (called). */
static uint32_t interpret(routine_t* routine, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    uint32_t pc = routine->address, next = pc + 4;
    uint32_t loaded = 0; /* the register the previous instruction loads */
    routine_t* callers[CALLS_DEEP];
    uint32_t returns[CALLS_DEEP];
    int i, depth = 0;

    running = routine->name;
    for (i = 1; i < 32; i++) {
        reg[i] = any();
    }
    reg[0] = 0, reg[4] = a0, reg[5] = a1, reg[6] = a2, reg[7] = a3, reg[29] = STACK, reg[31] = RETURN;
    memcpy(entered, reg, sizeof entered);
    while (pc != RETURN) {
        uint32_t index, word, op, rs, rt, rd, shift, function, target = next + 4;
        uint32_t previous = loaded;
        int reads_rs = 1, reads_rt = 0;
        int32_t immediate;
        int64_t product;

        if (pc < routine->address || pc - routine->address >= routine->count * 4) {
            const callee_t* callee;
            if (depth > 0 && pc == returns[depth - 1]) {
                routine = callers[--depth];
                running = routine->name;
                continue;
            }
            callee = callee_at(routine, pc);
            if (callee != NULL && callee->routine >= 0) {
                if (depth == CALLS_DEEP) {
                    stops("calls nested too deep", pc);
                }
                callers[depth] = routine, returns[depth++] = reg[31];
                routine = &routines[callee->routine];
                running = routine->name;
                continue;
            }
            if (callee != NULL) {
                reg[2] = call_native(callee, pc);
            } else if (called != NULL) {
                called(pc);
            } else {
                stops("a jump out of the routine", pc);
            }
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
        index = (pc - routine->address) / 4;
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
        } else if (op == 4 || op == 5 || op == 40 || op == 41 || op == 42 || op == 43 || op == 46) {
            reads_rt = 1;
        } else if (op == 16 || op == 18) {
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
            case 7: /* srav */
                reg[rd] = (int32_t)reg[rt] >> (reg[rs] & 31);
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
            case 26: /* div, which gives the R3000's numbers by zero and past the range */
                if (reg[rt] == 0) {
                    lo = (int32_t)reg[rs] < 0 ? 1 : 0xffffffffu, hi = reg[rs];
                } else if (reg[rs] == 0x80000000u && reg[rt] == 0xffffffffu) {
                    lo = 0x80000000u, hi = 0;
                } else {
                    lo = (int32_t)reg[rs] / (int32_t)reg[rt], hi = (int32_t)reg[rs] % (int32_t)reg[rt];
                }
                break;
            case 27: /* divu */
                if (reg[rt] == 0) {
                    lo = 0xffffffffu, hi = reg[rs];
                } else {
                    lo = reg[rs] / reg[rt], hi = reg[rs] % reg[rt];
                }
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
        case 6: /* blez */
            if ((int32_t)reg[rs] <= 0) {
                target = next + immediate * 4;
            }
            break;
        case 7: /* bgtz */
            if ((int32_t)reg[rs] > 0) {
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
        case 14: /* xori */
            reg[rt] = reg[rs] ^ (word & 0xffff);
            break;
        case 15: /* lui */
            reg[rt] = word << 16;
            break;
        case 16: /* mfc0 and mtc0 of the status register */
            if (rd != 12 || (rs != 0 && rs != 4) || (word & 0x7ff) != 0) {
                stops("an instruction the interpreter lacks", pc);
            }
            if (rs == 0) {
                reg[rt] = status;
                loaded = rt;
            } else {
                status = reg[rt];
            }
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
        case 34: /* lwl: the word's bytes up to the address, into the register's top ones */
            shift = (reg[rs] + immediate) & 3;
            reg[rt] = (reg[rt] & 0x00ffffffu >> shift * 8)
                | *(uint32_t*)at((reg[rs] + immediate) & ~3u, 4, pc) << (24 - shift * 8);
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
        case 38: /* lwr: the word's bytes from the address, into the register's low ones; after an lwl of the same
                  * register it reads that one's result, as the R3000 does */
            shift = (reg[rs] + immediate) & 3;
            reg[rt] = (reg[rt] & ~(0xffffffffu >> shift * 8))
                | *(uint32_t*)at((reg[rs] + immediate) & ~3u, 4, pc) >> shift * 8;
            loaded = rt;
            break;
        case 40: /* sb */
            *(uint8_t*)at(reg[rs] + immediate, 1, pc) = reg[rt];
            break;
        case 41: /* sh */
            *(uint16_t*)at(reg[rs] + immediate, 2, pc) = reg[rt];
            break;
        case 42: /* swl: the register's top bytes, into the word's bytes up to the address */
        {
            uint32_t* stored = at((reg[rs] + immediate) & ~3u, 4, pc);
            shift = (reg[rs] + immediate) & 3;
            *stored = (*stored & (shift == 3 ? 0 : 0xffffff00u << shift * 8)) | reg[rt] >> (24 - shift * 8);
            break;
        }
        case 43: /* sw */
            *(uint32_t*)at(reg[rs] + immediate, 4, pc) = reg[rt];
            break;
        case 46: /* swr: the register's low bytes, into the word's bytes from the address */
        {
            uint32_t* stored = at((reg[rs] + immediate) & ~3u, 4, pc);
            shift = (reg[rs] + immediate) & 3;
            *stored = (*stored & (shift == 0 ? 0 : 0xffffffffu >> (32 - shift * 8))) | reg[rt] << shift * 8;
            break;
        }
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

/* ---- the calls the test records ---- */

/* The functions the routines call that need the GPU, the display or the
 * console, which the test does not have (PSY-Z's GPU is ResetGraph's, and
 * GetGraphType answers what it found): the link (--wrap) gives each one's
 * calls to the recorder below, which keeps each side's calls, with what their
 * arguments point at, and gives both sides the same results, from 0 to 3. */
enum { RECORDS = 64, RECORDED_WORDS = 7, SHOWN_BYTES = 96 };

typedef struct record {
    const char* name;
    int count;
    uint32_t words[RECORDED_WORDS];
    uint32_t shown[RECORDED_WORDS]; /* a hash of the bytes a word points at in the RAM */
} record_t;

static record_t records[2][RECORDS];
static int recorded[2];
static uint32_t record_results[RECORDS];

static uint32_t shown(uint32_t address) {
    uint32_t hash = 2166136261u, i;
    if (address < 0x80000000u || address > RAM_END - SHOWN_BYTES) {
        return 0;
    }
    for (i = 0; i < SHOWN_BYTES; i++) {
        hash = (hash ^ *(uint8_t*)(uintptr_t)(address + i)) * 16777619u;
    }
    return hash;
}

static uint32_t record(const char* name, int count, const uint32_t* words) {
    record_t* call;
    int i;
    if (recording < 0) {
        printf("twin test: %s called outside a comparison\n", name);
        exit(1);
    }
    if (recorded[recording] == RECORDS) {
        recording = -1;
        printf("twin test: %s: more than %d calls to record\n", running, RECORDS);
        exit(1);
    }
    call = &records[recording][recorded[recording]];
    call->name = name, call->count = count;
    for (i = 0; i < count; i++) {
        call->words[i] = words[i];
        call->shown[i] = shown(words[i]);
    }
    return record_results[recorded[recording]++];
}

#define WORD(x) ((uint32_t)(uintptr_t)(x))

uint32_t __wrap_ClearOTagR(uint32_t ot, uint32_t count) {
    uint32_t words[] = { ot, count };
    return record("ClearOTagR", 2, words);
}

uint32_t __wrap_DrawOTag(uint32_t ot) {
    return record("DrawOTag", 1, &ot);
}

uint32_t __wrap_GetGraphType(void) {
    return record("GetGraphType", 0, NULL);
}

uint32_t __wrap_GetVideoMode(void) {
    return record("GetVideoMode", 0, NULL);
}

uint32_t __wrap_LoadClut2(uint32_t clut, uint32_t x, uint32_t y) {
    uint32_t words[] = { clut, x, y };
    return record("LoadClut2", 3, words);
}

uint32_t __wrap_LoadTPage(uint32_t pixels, uint32_t tp, uint32_t abr, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t words[] = { pixels, tp, abr, x, y, w, h };
    return record("LoadTPage", 7, words);
}

uint32_t __wrap_PutDispEnv(uint32_t env) {
    return record("PutDispEnv", 1, &env);
}

uint32_t __wrap_PutDrawEnv(uint32_t env) {
    return record("PutDrawEnv", 1, &env);
}

uint32_t __wrap_ResetGraph(uint32_t mode) {
    return record("ResetGraph", 1, &mode);
}

uint32_t __wrap_SetDispMask(uint32_t mask) {
    return record("SetDispMask", 1, &mask);
}

static uint32_t as_the_ps1s_function(uint32_t function);

/* PSY-Z's drive, as CdRead2 works it: the command, the byte its parameter
 * points to (on the stack, the interpreter's or the port's) and whether it
 * asks a result; and the callbacks it installs, routines of the test. */
uint32_t __wrap_CdControl(uint32_t command, uint32_t parameter, uint32_t result) {
    uint32_t words[] = { command, parameter ? *(uint8_t*)(uintptr_t)parameter : 0x100, result != 0 };
    return record("CdControl", 3, words);
}

uint32_t __wrap_CdDataCallback(uint32_t callback) {
    uint32_t word = as_the_ps1s_function((uint32_t)port_bridge_called_back(callback));
    return record("CdDataCallback", 1, &word);
}

uint32_t __wrap_CdReadyCallback(uint32_t callback) {
    uint32_t word = as_the_ps1s_function((uint32_t)port_bridge_called_back(callback));
    return record("CdReadyCallback", 1, &word);
}

/* The game's printf, the test's own outside a comparison. */
int __wrap_printf(const char* format, ...) {
    va_list arguments;
    int written;
    if (recording >= 0) {
        uint32_t word = WORD(format);
        return record("printf", 1, &word);
    }
    va_start(arguments, format);
    written = vprintf(format, arguments);
    va_end(arguments);
    return written;
}

static void compare_records(const char* name) {
    int i;
    if (recorded[0] != recorded[1]) {
        printf("twin test: %s's calls to what the test records: %d on the PS1 (first %s), %d in the port (first %s)\n",
            name, recorded[0], recorded[0] ? records[0][0].name : "none", recorded[1],
            recorded[1] ? records[1][0].name : "none");
        differs(name, "how many calls it makes to what the test records");
        return;
    }
    for (i = 0; i < recorded[0]; i++) {
        const record_t *a = &records[0][i], *b = &records[1][i];
        if (strcmp(a->name, b->name) != 0 || memcmp(a->words, b->words, a->count * sizeof *a->words) != 0
            || memcmp(a->shown, b->shown, a->count * sizeof *a->shown) != 0) {
            printf("twin test: %s's call %d: %s and %s\n", name, i, a->name, b->name);
            differs(name, "a call to what the test records");
            return;
        }
    }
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

/* The GTE's registers: the data registers, all but SXYP, which pushes, then
 * the control registers. Of the data registers IRGB, ORGB and LZCR follow
 * from others, which a write sets back. */
enum {
    GTE_REGISTERS = 32,
    GTE_SXYP = 15,
    GTE_IRGB = 28,
    GTE_ORGB = 29,
    GTE_LZCR = 31,
    GTE_CONTROL = 32,
    GTE_ALL = GTE_REGISTERS + GTE_CONTROL
};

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
        if (i != GTE_SXYP && i != GTE_IRGB && i != GTE_ORGB && i != GTE_LZCR) {
            Psyz_GteDataWrite(i, values[i]);
        }
    }
    for (i = 0; i < GTE_CONTROL; i++) {
        Psyz_GteCtrlWrite(i, values[GTE_REGISTERS + i]);
    }
}

/* The RAM's words that hold a routine's address, which the port's C holds as
 * that routine's in the port: they read as the PS1's in the comparison. */
enum { FUNCTION_WORDS = 4 };
static uint32_t function_words[FUNCTION_WORDS];
static int function_word_count;

/* A routine's address in the port as the PS1's; any other word as it is. */
static uint32_t as_the_ps1s_function(uint32_t function) {
    int j;
    for (j = 0; j < ROUTINES; j++) {
        if (routines[j].twin != NULL && function == WORD(routines[j].twin)) {
            return routines[j].address;
        }
    }
    return function;
}

static void as_the_ps1s(void) {
    int i;
    for (i = 0; i < function_word_count; i++) {
        uint32_t* word = (uint32_t*)(uintptr_t)function_words[i];
        *word = as_the_ps1s_function(*word);
    }
}

/* Puts the constant data of routine and of the routines it calls in the RAM. */
static void place_rodata(const routine_t* routine, int depth) {
    uint32_t i;
    if (routine->rodata_bytes != 0) {
        memcpy((void*)(uintptr_t)routine->rodata_address, routine->rodata, routine->rodata_bytes);
    }
    for (i = 0; i < routine->call_count && depth < CALLS_DEEP; i++) {
        if (routine->calls[i].routine >= 0) {
            place_rodata(&routines[routine->calls[i].routine], depth + 1);
        }
    }
}

/* The words some routines keep their return address in around a call
 * (return_words: InitGeom's to _patch_gte, the matrix stack's to printf).
 * The port's C, which returns as C does, keeps none: such a word it leaves as
 * it was reads as the words left it. */
static void as_the_words_keep_return(void) {
    const uint32_t* address;
    for (address = return_words; *address != 0; address++) {
        uint32_t offset = *address - RAM_ADDR;
        if (*(uint32_t*)(RAM + offset) == *(uint32_t*)(before + offset)) {
            *(uint32_t*)(RAM + offset) = *(uint32_t*)(original + offset);
        }
    }
}

/* Runs routine and the port's C with the same arguments, the first four in
 * registers and the rest on the stack, over the same RAM and GTE, and leaves
 * the RAM as it was. Their results must agree too in result's bits: those of
 * the type the function returns, which in the port fills no more of its
 * register. */
static void compare_routine(routine_t* routine, uint32_t result, const uint32_t* arguments, int count) {
    uint32_t gte_before[GTE_ALL], gte_original[GTE_ALL], gte_twin[GTE_ALL], returned, twin_returned;
    uint32_t words[12] = { 0 };
    native_t twin = (native_t)routine->twin;
    int i;

    runs++;
    memcpy(words, arguments, count * sizeof *words);
    memcpy((void*)(uintptr_t)(STACK + 16), words + 4, 32);
    place_rodata(routine, 0);
    memcpy(before, RAM, RAM_BYTES);
    read_gte(gte_before);
    for (i = 0; i < RECORDS; i++) {
        record_results[i] = below(4);
    }
    recorded[0] = recorded[1] = 0;
    recording = 0;
    returned = interpret(routine, words[0], words[1], words[2], words[3]);
    recording = -1;
    memset((void*)(uintptr_t)(STACK - STACK_BYTES), 0, STACK_BYTES + ARGUMENT_BYTES);
    memcpy(original, RAM, RAM_BYTES);
    read_gte(gte_original);

    memcpy(RAM, before, RAM_BYTES);
    write_gte(gte_before);
    recording = 1;
    twin_returned = twin(words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7], words[8],
        words[9], words[10], words[11]);
    recording = -1;
    if (((twin_returned ^ returned) & result) != 0) {
        differs(routine->name, "its result");
    }
    memset((void*)(uintptr_t)(STACK - STACK_BYTES), 0, STACK_BYTES + ARGUMENT_BYTES);
    as_the_ps1s();
    as_the_words_keep_return();
    read_gte(gte_twin);
    if (memcmp(original, RAM, RAM_BYTES) != 0) {
        differs(routine->name, "the RAM");
    }
    if (memcmp(gte_original, gte_twin, sizeof gte_twin) != 0) {
        differs(routine->name, "the GTE");
    }
    compare_records(routine->name);
    memcpy(RAM, before, RAM_BYTES);
}

/* The routine name, with four arguments. */
static void compare_all(const char* name, int result, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    uint32_t arguments[] = { a0, a1, a2, a3 };
    compare_routine(find(name), result ? 0xffffffffu : 0, arguments, 4);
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
        if (i != GTE_SXYP && i != GTE_IRGB) {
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

/* ---- the divisions ---- */

/* Whether routine is one of divisions.c's. */
static int is_division(const routine_t* routine) {
    return strncmp(routine->name, "test_divide_", 12) == 0;
}

/* Each over every pair of the edges, by zero and past the range among them,
 * then at random. They work in registers, so the RAM is not compared. */
static void test_divisions(int count) {
    static const uint32_t edges[] = { 0, 1, 2, 3, 100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x20000, 0x7fffffff,
        0x80000000u, 0x80000001u, 0xffff8000u, 0xffffff9cu, 0xffffffffu };
    enum { EDGES = sizeof edges / sizeof *edges };
    int i, j;
    for (i = 0; i < ROUTINES; i++) {
        routine_t* routine = &routines[i];
        if (!is_division(routine)) {
            continue;
        }
        for (j = 0; j < EDGES * EDGES + count; j++) {
            uint32_t a = j < EDGES * EDGES ? edges[j / EDGES] : (uint32_t)number();
            uint32_t b = j < EDGES * EDGES ? edges[j % EDGES] : (uint32_t)number();
            uint32_t divisor = b;
            if (strcmp(routine->name, "test_divide_by_memory") == 0) {
                *(uint32_t*)(uintptr_t)ARENA = b;
                divisor = ARENA;
            }
            runs++;
            if (routine->twin(a, divisor, 0, 0) != interpret(routine, a, divisor, 0, 0)) {
                printf("twin test: %s of 0x%08x by 0x%08x\n", routine->name, a, b);
                differs(routine->name, "its result");
            }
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

static void start_thread(int slot, port_game_function_t code) {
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
void PORT_GAME_CALL battle_script_route_event_input(void) {
    hook();
}

void PORT_GAME_CALL world_script_update_event_input_state(void) {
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

static uint32_t PORT_GAME_CALL call_target(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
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
static void PORT_GAME_CALL runs_on(void) {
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
static void PORT_GAME_CALL ends(void) {
    int slot = *scheduler->current;
    unsigned thread = thread_of[slot];
    goes_on(slot, thread, 1);
    yield_deep(below(20), slot, thread);
    *slot_word(slot, SLOT_RUNNING) = 0;
    yield(slot, thread);
    starts[slot] = 1; /* resumed, it returns */
}

/* One that returns after a yield, and so starts again. */
static void PORT_GAME_CALL starts_again(void) {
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
static void PORT_GAME_CALL reads_low(void) {
    goes_on(1, thread_of[1], 1);
    low_word = read_word((const volatile uint32_t*)(uintptr_t)0x100);
    for (;;) {
        yield(1, thread_of[1]);
    }
}

/* The main loop: it starts, stops and resumes threads at random, and copies
 * a slot to put it back later, as the game does with the event's. */
static void test_threads(const scheduler_t* module, int count) {
    static const port_game_function_t codes[] = { runs_on, ends, starts_again };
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

/* ---- the Psy-Q libraries the port compiles ---- */

/* The libraries' globals, by the names the program gives them (globals.ld). */
#define NAMED(type, name, label) extern type name __asm__(LABEL(__USER_LABEL_PREFIX__, label))
extern int16_t g_psyq_gte_sine_quarter_table[], g_psyq_gte_atan_ratio_table[];
extern uint8_t Font[], g_psyq_gpu_font_asset[];
extern int32_t g_psyq_gpu_font_window_count, g_psyq_gpu_default_font_window, g_psyq_gpu_font_allocated_characters;
extern uint32_t g_psyq_gpu_font_hex_digits, g_psyq_gpu_printf;
extern uint16_t g_psyq_gpu_font_tpage, g_psyq_gpu_font_clut;
extern uint8_t g_psyq_gpu_font_clut_y_offset_immediate;
extern uint32_t GsOUT_PACKET_P, PSDCNT;
extern int32_t HWD0, VWD0;
extern uint8_t GsDISPENV[], GsIDMATRIX[], g_psyq_gs_clear_tile[];
NAMED(int16_t, gs_draw_buffer, "world.PSDIDX");
NAMED(int16_t, gs_offset_mode, "world.PSDGPU");
NAMED(int16_t, gs_offset_x, "world.GsORGOFSX");
NAMED(int16_t, gs_offset_y, "world.GsORGOFSY");
NAMED(uint8_t, gs_position[], "world.POSITION");
NAMED(uint8_t, gs_clip[], "world.CLIP2");
NAMED(uint8_t, gs_draw_environment[], "world.GsDRAWENV");
NAMED(uint8_t, gs_buffer_x[], "world.PSDOFSX");
NAMED(uint8_t, gs_buffer_y[], "world.PSDOFSY");

/* The GTE's control registers at random: rotation, translation, light,
 * color, offsets, projection and depth cueing. */
static void random_gte(void) {
    int i;
    for (i = 0; i < GTE_CONTROL - 1; i++) {
        Psyz_GteCtrlWrite(i, any());
    }
}

/* The routine name with count arguments, and the bits of its result. */
static void compare_with(const char* name, uint32_t result, int count, ...) {
    uint32_t arguments[12];
    va_list list;
    int i;
    va_start(list, count);
    for (i = 0; i < count; i++) {
        arguments[i] = va_arg(list, uint32_t);
    }
    va_end(list);
    compare_routine(find(name), result, arguments, count);
}

static void test_library_math(int count) {
    fill(WORD(g_psyq_gte_sine_quarter_table), 2052);
    fill(WORD(g_psyq_gte_atan_ratio_table), 2052);
    while (count-- > 0) {
        uint32_t matrices = ARENA, vectors = ARENA + 0x100;
        int32_t x = (int32_t)any() >> below(32), y = (int32_t)any() >> below(32);

        compare_result("main.rsin", number(), 0, 0, 0);
        compare_result("main.rcos", number(), 0, 0, 0);
        compare_result("main.sin_1", below(4096), 0, 0, 0);
        compare_result("main.Lzc", number(), 0, 0, 0);
        compare_result("main.csqrt", (int32_t)any() >> below(32), 0, 0, 0);
        compare_result("main.psyq_gte_csqrt_kernel", (int32_t)any() >> below(32), 0, 0, 0);
        if (below(8) == 0) {
            x = 0;
        }
        if (below(8) == 0) {
            y = 0;
        }
        compare_result("main.ratan2", y, x, 0, 0);
        fill(ARENA, 0x200);
        random_gte();
        compare_result("main.MulMatrix0", matrices, matrices + 0x20, matrices + 0x40, 0);
        compare_result("main.MulMatrix2", matrices, matrices + 0x20, 0, 0);
        compare_result("main.ScaleMatrixL", matrices, vectors, 0, 0);
        compare("main.RotTransSV", vectors, vectors + 0x10, vectors + 0x20, 0);
    }
}

/* LIBGTE's tables, its matrix stack's offset and its 20 entries. */
extern uint32_t g_psyq_gte_sin_cos_table[];
extern int16_t g_psyq_gte_sqrt_table[], g_psyq_gte_inv_sqrt_table[];
extern int32_t g_psyq_gte_matrix_stack_offset;

/* The GTE's data registers at random, but for those that follow from others. */
static void random_gte_data(void) {
    int i;
    for (i = 0; i < GTE_REGISTERS; i++) {
        if (i != GTE_SXYP && i != GTE_IRGB && i != GTE_ORGB && i != GTE_LZCR) {
            Psyz_GteDataWrite(i, any());
        }
    }
}

/* A 32-bit vector component: any, past 16 bits or within them, or small. */
static uint32_t component(void) {
    switch (below(4)) {
    case 0:
        return any();
    case 1:
        return (int32_t)any() >> below(32);
    case 2:
        return (int16_t)any();
    default:
        return around(40);
    }
}

/* A component VectorNormal squares without its worker's adds trapping: any
 * above, its low half within 0x6000 of 0, or small. */
static uint32_t normal_component(void) {
    int32_t low = below(3) ? around(0x6000) : around(10);
    return (below(2) ? any() & 0xffff0000u : 0) | (uint16_t)low;
}

/* A matrix stack offset the game can hold, a frame's from the empty stack to
 * the full one, or one past the end PushMatrix (push) or PopMatrix checks. A
 * frame outside the stack the game never reaches, and the port's C cannot
 * write there as the words do: its compiler takes the frame to lie within the
 * stack, and so apart from the offset. */
static int32_t stack_offset(int push) {
    if (below(4) == 0) {
        return push ? 640 + 4 * (int32_t)below(64) : -4 * (int32_t)below(64);
    }
    return 32 * (int32_t)below(21);
}

/* InitGeom's call to _patch_gte, which patches the BIOS's exception handler:
 * the port has neither, and the test takes it. */
static unsigned patches;

static void patch_called(uint32_t address) {
    (void)address;
    patches++;
}

static void test_library_gte(int count) {
    fill(WORD(g_psyq_gte_sin_cos_table), 0x4000);
    fill((WORD(g_psyq_gte_sqrt_table) & ~3u) - 0x200, 0x400);
    fill((WORD(g_psyq_gte_inv_sqrt_table) & ~3u) - 0x200, 0x400);
    while (count-- > 0) {
        uint32_t a = ARENA + 4 * below(64), b = ARENA + 4 * below(64), c = ARENA + 4 * below(64);
        uint32_t d = ARENA + 4 * below(64), e = ARENA + 4 * below(64), f = ARENA + 4 * below(64);
        uint32_t* word = (uint32_t*)(uintptr_t)ARENA;
        int i;

        fill(ARENA, 0x200);
        for (i = 0; i < 0x80; i++) {
            if (below(2)) {
                word[i] = component();
            }
        }
        random_gte();
        random_gte_data();
        compare_result("main.NormalClip", any(), any(), any(), 0);
        compare_result("main.ReadGeomScreen", 0, 0, 0, 0);
        compare("main.RotTrans", a, b, c, 0);
        compare_result("main.RotTransPers", a, b, c, d);
        compare_with("main.RotTransPers3", 0xffffffffu, 8, a, b, c, d, e, f, ARENA + 4 * below(64), ARENA);
        compare_with("main.RotTransPers4", 0xffffffffu, 10, a, b, c, d, e, f, ARENA + 4 * below(64),
            ARENA + 4 * below(64), ARENA + 4 * below(64), ARENA + 4 * below(64));
        compare("main.SetBackColor", component(), component(), component(), 0);
        compare("main.SetFarColor", component(), component(), component(), 0);
        compare("main.SetGeomOffset", component(), component(), 0, 0);
        compare("main.SetGeomScreen", component(), 0, 0, 0);
        compare("main.SetRotMatrix", a, 0, 0, 0);
        compare("main.SetLightMatrix", a, 0, 0, 0);
        compare("main.SetColorMatrix", a, 0, 0, 0);
        compare("main.SetTransMatrix", a, 0, 0, 0);
        compare_result("main.MulMatrix", a, b, 0, 0);
        compare_result("main.ScaleMatrix", a, b, 0, 0);
        compare_result("main.TransMatrix", a, b, 0, 0);
        compare_result("main.ApplyMatrixLV", a, b, c, 0);
        compare_result("main.RotMatrix", a, b, 0, 0);
        compare_result("main.SquareRoot0", number(), 0, 0, 0);
        compare_result("main.SquareRoot12", number(), 0, 0, 0);

        /* A vector of components it can square, or 0 at times. */
        for (i = 0; i < 3; i++) {
            ((uint32_t*)(uintptr_t)a)[i] = below(16) ? normal_component() : 0;
        }
        compare_result("main.VectorNormal", a, b, 0, 0);

        g_psyq_gte_matrix_stack_offset = stack_offset(1);
        compare("main.PushMatrix", 0, 0, 0, 0);
        g_psyq_gte_matrix_stack_offset = stack_offset(0);
        compare("main.PopMatrix", 0, 0, 0, 0);

        patches = 0;
        called = patch_called;
        compare("main.InitGeom", 0, 0, 0, 0);
        called = NULL;
        if (patches != 1) {
            differs("main.InitGeom", "its call to _patch_gte");
        }
    }
}

static void test_library_primitives(int count) {
    static const char* const setters[] = { "main.SetPolyF3", "main.SetPolyFT3", "main.SetPolyG3", "main.SetPolyGT3",
        "main.SetPolyF4", "main.SetPolyFT4", "main.SetPolyG4", "main.SetPolyGT4", "main.SetSprt8", "main.SetSprt16",
        "main.SetSprt", "main.SetTile1", "main.SetTile8", "main.SetTile16", "main.SetTile", "main.SetLineF2",
        "main.SetLineG2", "main.SetLineF3", "main.SetLineG3", "main.SetLineF4", "main.SetLineG4", "main.SetBlockFill",
        "main.SetDrawMove" };
    while (count-- > 0) {
        uint32_t primitive = ARENA + 4 * below(64), ot = ARENA + 0x100 + 4 * below(32);
        size_t i;

        fill(ARENA, 0x400);
        for (i = 0; i < sizeof setters / sizeof *setters; i++) {
            compare(setters[i], primitive, 0, 0, 0);
        }
        compare("main.SetSemiTrans", primitive, below(2) ? below(2) : any(), 0, 0);
        compare("main.SetShadeTex", primitive, below(2) ? below(2) : any(), 0, 0);
        compare("main.AddPrim", ot, primitive, 0, 0);
        compare("main.AddPrims", ot, primitive, ARENA + 0x200 + 4 * below(64), 0);
        compare_with("main.GetClut", 0xffff, 2, any(), any());
        compare_with("main.GetTPage", 0xffff, 4, any(), any(), any(), any());
        compare_with("main.SetDefDispEnv", 0xffffffffu, 5, primitive, any(), any(), any(), any());
    }
}

/* ---- the font ---- */

/* A font window, psyq_font_window_t: its TILE, its DR_MODE and the rest. */
enum {
    WINDOW_BYTES = 48,
    WINDOW_TILE_CODE = 7,
    WINDOW_TILE_X = 8,
    WINDOW_TILE_Y = 10,
    WINDOW_TILE_W = 12,
    WINDOW_TILE_H = 14,
    WINDOW_LIMIT = 28,
    WINDOW_SPRITES = 32,
    WINDOW_TEXT = 36,
    WINDOW_COUNT = 40,
    WINDOW_NO_WRAP = 44,
    WINDOWS = 8,
};
#define FONT_TEXTS   (ARENA + 0x3000) /* 0x100 for each window */
#define FONT_SPRITES (ARENA + 0x4000) /* 0x400 for each window */

static void* window_field(int window, int offset) {
    return Font + window * WINDOW_BYTES + offset;
}

/* Windows that hold text and sprites in the arena, with limits that keep them
 * there. */
static void random_windows(void) {
    int window;
    fill(WORD(Font), WINDOWS * WINDOW_BYTES);
    g_psyq_gpu_font_window_count = 1 + below(WINDOWS);
    g_psyq_gpu_default_font_window = below(WINDOWS);
    for (window = 0; window < WINDOWS; window++) {
        int32_t limit = below(4) ? below(64) : below(200);
        *(int32_t*)window_field(window, WINDOW_LIMIT) = limit;
        *(int32_t*)window_field(window, WINDOW_COUNT) = below(limit + 2);
        *(uint32_t*)window_field(window, WINDOW_TEXT) = FONT_TEXTS + 0x100 * window;
        *(uint32_t*)window_field(window, WINDOW_SPRITES) = FONT_SPRITES + 0x400 * window;
        *(int32_t*)window_field(window, WINDOW_NO_WRAP) = below(2) ? below(2) : any();
        *(uint8_t*)window_field(window, WINDOW_TILE_CODE) = below(2) ? 0 : any();
        *(int16_t*)window_field(window, WINDOW_TILE_X) = around(300);
        *(int16_t*)window_field(window, WINDOW_TILE_Y) = around(300);
        *(int16_t*)window_field(window, WINDOW_TILE_W) = below(300);
        *(int16_t*)window_field(window, WINDOW_TILE_H) = below(300);
    }
}

/* The default window without text at times, which the font reads only for an
 * id that is not a window's. */
static void maybe_without_text(void) {
    if (below(4) == 0) {
        *(uint32_t*)window_field(g_psyq_gpu_default_font_window, WINDOW_TEXT) = 0;
    }
}

/* A character the font draws, or one of its controls. */
static char font_character(void) {
    static const char controls[] = "\t\n  ~";
    return below(4) ? (char)(33 + below(94)) : controls[below(sizeof controls - 1)];
}

static void test_font(int count) {
    routine_t* load = find("main.FntLoad");
    routine_t patched = *load;
    uint32_t words[64], immediate = (WORD(&g_psyq_gpu_font_clut_y_offset_immediate) - load->address) / 4;

    if (load->count > 64 || immediate >= load->count || (load->words[immediate] & 0xffff) != 128) {
        differs("main.FntLoad", "where the immediate main_gfx_load_efc_fnt writes is");
        return;
    }
    memcpy(words, load->words, load->count * 4);
    patched.words = words;
    while (count-- > 0) {
        int window, i;

        fill(ARENA, 0x6000);
        random_windows();
        fill(WORD(g_psyq_gpu_font_asset), 2560);

        /* FntLoad with the CLUT's row the game writes into its code, which the port reads there. */
        words[immediate] = (words[immediate] & 0xffff0000u) | (below(2) ? 128 : below(256));
        memcpy((void*)(uintptr_t)load->address, words, load->count * 4);
        {
            uint32_t arguments[] = { below(1024), below(512) };
            compare_routine(&patched, 0, arguments, 2);
        }

        function_words[0] = WORD(&g_psyq_gpu_printf), function_word_count = 1;
        compare("main.SetDumpFnt", around(10), 0, 0, 0);
        function_word_count = 0;

        g_psyq_gpu_font_window_count = below(WINDOWS + 1);
        g_psyq_gpu_font_allocated_characters = below(2) ? below(200) : 1000 + below(40);
        compare_with(
            "main.FntOpen", 1, 6, around(512), around(512), below(3) ? below(256) : 0, below(256), below(3), below(80));

        /* FntFlush over text with its controls, the color's among them. */
        random_windows();
        for (window = 0; window < WINDOWS; window++) {
            char* text = (char*)(uintptr_t)(FONT_TEXTS + 0x100 * window);
            int length = below(80);
            for (i = 0; i < length; i++) {
                text[i] = font_character();
                if (text[i] == '~' && i + 4 < length && below(2)) {
                    text[++i] = 'c', text[++i] = '0' + below(10), text[++i] = '0' + below(10);
                    text[++i] = '0' + below(10);
                }
            }
            text[length] = 0;
        }
        window = below(4) ? below(g_psyq_gpu_font_window_count) : around(20);
        if (window < 0 || window >= g_psyq_gpu_font_window_count) {
            maybe_without_text();
        }
        compare_result("main.FntFlush", window, 0, 0, 0);
    }
}

/* FntPrint with a format of what it supports and the arguments it takes. */
static void test_font_print(int count) {
    static const char conversions[] = "dxXcs";
    char* hex = (char*)(uintptr_t)(ARENA + 0x2f00);

    memcpy(hex, "0123456789ABCDEF", 17);
    while (count-- > 0) {
        uint32_t arguments[12], format = ARENA + 0x2000, strings = ARENA + 0x2800;
        char* text = (char*)(uintptr_t)format;
        int used = 0, length = 0, pieces = below(12), i;

        fill(ARENA, 0x2f00);
        random_windows();
        g_psyq_gpu_font_hex_digits = WORD(hex);
        if (below(2)) {
            arguments[used++] = below(g_psyq_gpu_font_window_count);
        } else {
            maybe_without_text();
        }
        arguments[used++] = format;
        for (i = 0; i < pieces; i++) {
            char conversion = conversions[below(sizeof conversions - 1)];
            if (below(3) || used == 12) {
                text[length++] = below(8) ? (char)(32 + below(95)) : '%';
                if (text[length - 1] == '%') {
                    text[length++] = '%';
                }
                continue;
            }
            text[length++] = '%';
            if (below(2)) {
                if (below(2)) {
                    text[length++] = '0';
                }
                text[length++] = '1' + below(9);
                if (below(3) == 0) {
                    text[length++] = '0' + below(10);
                }
            }
            text[length++] = conversion;
            if (conversion == 's') {
                char* string = (char*)(uintptr_t)strings;
                int size = below(20), j;
                for (j = 0; j < size; j++) {
                    string[j] = (char)(1 + below(255));
                }
                string[size] = 0;
                arguments[used++] = strings;
                strings += 32;
            } else {
                arguments[used++] = conversion == 'd' ? (uint32_t)number() : any();
            }
        }
        text[length] = 0;
        compare_routine(find("main.FntPrint"), 0xffffffffu, arguments, used);
    }
}

/* ---- LIBGS ---- */

/* A GsOT in the arena, its table past it with room before for a z below the
 * table's offset. */
#define GS_OT      ARENA
#define GS_TABLE   (ARENA + 0x1000)
#define GS_PACKETS (ARENA + 0x2000)
#define GS_OBJECT  (ARENA + 0x3000)

static void random_gs(void) {
    uint32_t* ot = (uint32_t*)(uintptr_t)GS_OT;
    fill(ARENA, 0x4000);
    ot[0] = below(8);                 /* length */
    ot[1] = GS_TABLE;                 /* org */
    ot[2] = below(16);                /* offset */
    ot[4] = GS_TABLE + 4 * below(64); /* tag */
    GsOUT_PACKET_P = GS_PACKETS + 4 * below(16);
    gs_draw_buffer = below(2);
    gs_offset_mode = below(2) ? 0 : any();
    gs_offset_x = around(512), gs_offset_y = around(512);
    fill(WORD(gs_position), 4);
    fill(WORD(gs_clip), 8);
    fill(WORD(gs_draw_environment), 92);
    fill(WORD(gs_buffer_x), 4);
    fill(WORD(gs_buffer_y), 4);
    fill(WORD(GsDISPENV), 20);
    GsDISPENV[17] = below(2); /* isrgb24 */
    fill(WORD(GsIDMATRIX), 32);
    HWD0 = any(), VWD0 = any();
    PSDCNT = below(4) ? any() : 0xffffffffu;
    random_gte();
}

static void test_libgs(int count) {
    while (count-- > 0) {
        uint32_t* object = (uint32_t*)(uintptr_t)GS_OBJECT;
        uint32_t z = below(80);

        random_gs();
        compare("world.GsSetWorkBase", GS_PACKETS + 4 * below(16), 0, 0, 0);
        compare_result("world.GsGetActiveBuff", 0, 0, 0, 0);
        compare("world.GsSetClip2D", GS_OBJECT, 0, 0, 0);
        compare("world.GsClearOt", below(0x10000), below(0x10000), GS_OT, 0);
        compare("world.GsDrawOt", GS_OT, 0, 0, 0);
        compare("world.GsSortClear", below(256), below(256), below(256), GS_OT);
        compare("world.GsSetDrawBuffClip", 0, 0, 0, 0);
        compare("world.GsSetDrawBuffOffset", 0, 0, 0, 0);
        compare("world.GsDefDispBuff", below(1024), below(512), below(1024), below(512));
        compare("world.GsSwapDispBuff", 0, 0, 0, 0);
        compare("world.GsInit3D", 0, 0, 0, 0);
        patches = 0;
        called = patch_called;
        compare_with("world.GsInitGraph", 0, 5, 1 + below(1024), 1 + below(512), below(0x40), below(2), below(2));
        called = NULL;
        if (patches != 1) {
            differs("world.GsInitGraph", "its call to _patch_gte, through InitGeom");
        }
        compare_with("world.GsInitGraph2", 0, 5, 1 + below(1024), 1 + below(512), below(0x40), below(2), below(2));

        /* A TIM's header, with or without its CLUT, its blocks in the arena. */
        object[0] = below(2) ? 8 | below(4) : below(4);
        object[1] = 12 + 4 * below(64);
        compare("world.GsGetTimInfo", GS_OBJECT, GS_OBJECT + 0x800, 0, 0);

        /* The sorters, over a sprite, a line, a box and a polygon at random. */
        object[0] = below(2) ? any() & ~0x80000000u : any();
        object[1] = any();
        if (below(2)) {
            object[0] &= ~(1u << 27);
        }
        if (below(4) == 0) {
            object[2] &= below(2) ? 0xffff0000u : 0xffff; /* w or h 0 */
        }
        if (below(2)) {
            object[7] = 0x10001000; /* scale 1.0 on both axes */
            if (below(2)) {
                object[8] = 0; /* no rotation */
                object[0] &= below(2) ? ~0xc00000u : ~0u;
            }
        }
        compare("world.GsSortSprite", GS_OBJECT, GS_OT, z, 0);
        compare("world.GsSortFastSprite", GS_OBJECT, GS_OT, z, 0);
        compare("world.GsSortFlipSprite", GS_OBJECT, GS_OT, z, 0);
        compare("world.GsSortLine", GS_OBJECT, GS_OT, z, 0);
        compare("world.GsSortBoxFill", GS_OBJECT, GS_OT, z, 0);
        compare("world.GsSortPoly", GS_OBJECT, GS_OT, z, 0);
    }
}

/* ---- LIBCD's stream ---- */

extern uint32_t g_psyq_cd_stream_ring, g_psyq_cd_stream_ring_sectors, g_psyq_cd_stream_write_index;
extern uint32_t g_psyq_cd_stream_frame_start_index, g_psyq_cd_stream_read_index, g_psyq_cd_stream_end_frame;
extern uint32_t g_psyq_cd_stream_frame_callback, g_psyq_cd_stream_frame_dma_pending;
extern int32_t g_psyq_cd_stream_skip_sector_position;
extern uint8_t g_psyq_cd_backloc[];

/* A ring of up to 48 sector records of 32 bytes, their data after them, 2016
 * bytes each, and where the stream's functions leave what they return. */
enum { STREAM_SECTORS = 48, STREAM_RECORD_BYTES = 32, STREAM_PAYLOAD_BYTES = 2016 };
#define STREAM_RING ARENA
#define STREAM_OUT  (ARENA + 0x20000)

/* The frame callback data_ready_callback calls, the same function on both
 * sides: it counts its calls in the RAM. */
static void PORT_GAME_CALL stream_frame_callback(void) {
    (*(uint32_t*)(uintptr_t)STREAM_OUT)++;
}

static void stream_called(uint32_t address) {
    if (address != WORD(stream_frame_callback)) {
        differs("main.data_ready_callback", "what its words call");
        return;
    }
    stream_frame_callback();
}

/* A ring of records in every state (StFREE to StLOCK, and one past), of 0
 * to 8 sectors a frame, its indices anywhere in it. Returns its sectors. */
static uint32_t random_ring(void) {
    uint32_t sectors = 1 + below(STREAM_SECTORS), i;
    fill(STREAM_RING, STREAM_SECTORS * (STREAM_RECORD_BYTES + STREAM_PAYLOAD_BYTES));
    for (i = 0; i < sectors; i++) {
        uint16_t* record = (uint16_t*)(uintptr_t)(STREAM_RING + STREAM_RECORD_BYTES * i);
        record[0] = below(6);
        record[3] = below(9); /* nSectors */
    }
    g_psyq_cd_stream_ring = STREAM_RING;
    g_psyq_cd_stream_ring_sectors = sectors;
    g_psyq_cd_stream_write_index = below(sectors);
    g_psyq_cd_stream_read_index = below(sectors);
    g_psyq_cd_stream_frame_start_index = below(sectors);
    g_psyq_cd_stream_end_frame = below(2) ? 0 : any();
    return sectors;
}

static void test_stream(int count) {
    while (count-- > 0) {
        uint32_t sectors = random_ring(), first = below(sectors);
        uint32_t payload = STREAM_RING + sectors * STREAM_RECORD_BYTES;

        compare("main.init_ring_status", first, below(sectors - first + 1), 0, 0);
        compare("main.StClearRing", 0, 0, 0, 0);
        compare("main.StSetRing", STREAM_RING, 1 + below(STREAM_SECTORS), 0, 0);
        compare("main.StSetMask", any(), any(), any(), 0);
        compare_with("main.StSetStream", 0, 5, any(), any(), any(), any(), any());
        compare("main.StRingStatus", STREAM_OUT, STREAM_OUT + 2, 0, 0);
        compare_result("main.StGetNext", STREAM_OUT, STREAM_OUT + 4, 0, 0);
        compare_result("main.StFreeRing",
            payload + STREAM_PAYLOAD_BYTES * below(sectors) + (below(8) ? 0 : 4 * below(STREAM_PAYLOAD_BYTES / 4)), 0,
            0, 0);
        fill(WORD(g_psyq_cd_backloc), 8);
        g_psyq_cd_stream_skip_sector_position = below(2);
        compare_result("main.StGetBackloc", STREAM_OUT, 0, 0, 0);
        g_psyq_cd_stream_frame_callback = below(2) ? WORD(stream_frame_callback) : 0;
        g_psyq_cd_stream_frame_dma_pending = any();
        called = stream_called;
        compare("main.data_ready_callback", 0, 0, 0, 0);
        called = NULL;
        compare("main.mem2mem", STREAM_OUT, STREAM_RING + 4 * below(64), below(64), any());
        compare_result("main.CdRead2", any() & 0x1ff, 0, 0, 0);
    }
}

/* ---- the reset ---- */

static int loops;
static uintptr_t loop_frame;
static void* program_thread;

/* Resets, and never returns. */
static void PORT_GAME_CALL reset(void) {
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
void PORT_GAME_CALL main_system_run_game_loop(void) {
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

static void PORT_GAME_CALL game_main(void) {
    uint32_t stored = 0;
    find("main_system_store_stack_pointer")->twin((uint32_t)(uintptr_t)&stored, 0, 0, 0);
    main_system_run_game_loop();
}

const port_game_function_t port_game_main = game_main;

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
    /* Their words work the drive's and the DMA's registers, which the port's
     * forms leave to PSY-Z's drive. */
    "main.StCdInterrupt",
    "main.StUnSetRing",
    "main.dma_execute",
    "main.psyq_cd_stream_ready_callback",
    /* Their words call the BIOS, which the test does not have. */
    "main.bcopy",
    "main.bzero",
    "battle.thread_get_current_global_pointer",
    "main_overlay_battle_entry_stub",
    "main_restore_game_loop_stack_pointer",
    "main_system_frame_hook",
    "main_system_store_stack_pointer",
    "wldcore_system_restore_previous_stack",
    "wldcore_system_switch_to_stack",
    "world.thread_get_current_global_pointer",
};

/* The instructions of a routine that nothing reaches. */
static const struct unreachable {
    const char* name;
    uint32_t count;
} unreachable[] = {
    /* A jump behind a jump. */
    { "battle_map_queue_textured_triangles", 2 },
    { "battle_map_queue_textured_quads", 2 },
    { "battle_map_queue_untextured_triangles", 2 },
    { "battle_map_queue_untextured_quads", 2 },
    /* The shift left for a scale of 0 or more: Lzc counts 1 to 32 bits, so
     * the scale stays below 0. */
    { "main.csqrt", 3 },
    /* The second shift of a positive component's high bits, for each of
     * the three: the delay slot of the branch on its sign shifts them, and
     * the branch jumps past this one. */
    { "main.ApplyMatrixLV", 3 },
};

static int listed(const char* name, const char* const* list, size_t count) {
    while (count-- > 0) {
        if (strcmp(list[count], name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The traps ASPSX puts after a division: break 7 for a divisor of zero, and
 * break 6 for a divisor of -1 and a dividend of 0x80000000, after the test of
 * the dividend, which runs only for a divisor of -1. */
enum { BREAK_ZERO = 0x0007000d, BREAK_OVERFLOW = 0x0006000d };

static int traps_only(const routine_t* routine, uint32_t j) {
    uint32_t k;
    for (k = j; k < routine->count && k <= j + 2; k++) {
        if (routine->words[k] == BREAK_OVERFLOW) {
            return 1;
        }
    }
    return routine->words[j] == BREAK_ZERO;
}

/* Every routine runs whole, but for its division's traps and what
 * unreachable lists, or is one not_compared lists. Returns how many ran. */
static int check_coverage(void) {
    int ran = 0, i;
    for (i = 0; i < ROUTINES; i++) {
        const routine_t* routine = &routines[i];
        uint32_t missed = 0, traps = 0, first[8], j;
        uint32_t dead = 0;

        if (listed(routine->name, not_compared, sizeof not_compared / sizeof *not_compared)) {
            continue;
        }
        for (j = 0; j < sizeof unreachable / sizeof *unreachable; j++) {
            if (strcmp(unreachable[j].name, routine->name) == 0) {
                dead = unreachable[j].count;
            }
        }
        for (j = 0; j < routine->count; j++) {
            if (routine->hits[j] != 0) {
                continue;
            }
            if (traps_only(routine, j)) {
                traps++;
                continue;
            }
            if (missed < 8) {
                first[missed] = routine->address + 4 * j;
            }
            missed++;
        }
        if (missed != dead) {
            printf("twin test: %u of %s's %u instructions never ran, and %u cannot (and %u only trap):", missed,
                routine->name, routine->count, dead, traps);
            for (j = 0; j < missed && j < 8; j++) {
                printf(" 0x%08x", first[j]);
            }
            printf("\n");
            differences++;
        }
        ran++;
    }
    return ran;
}

static int scale;

/* The tests, on the game's main thread, as the game's code runs. */
static int run_tests(void) {
    int compared, operations = 0, divisions = 0, i;

    test_math(5000 * scale);
    test_clears(200 * scale);
    test_font_glyphs(400 * scale);
    test_blits(400 * scale);
    test_map(1000 * scale);
    test_gte_operations(100 * scale);
    test_divisions(1000 * scale);
    test_thread_reads(100 * scale);
    test_copies(200 * scale);
    test_texts(200 * scale);
    test_library_math(2000 * scale);
    test_library_gte(2000 * scale);
    test_library_primitives(300 * scale);
    test_font(300 * scale);
    test_font_print(1000 * scale);
    test_libgs(1000 * scale);
    test_stream(1000 * scale);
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
        divisions += is_division(&routines[i]);
    }
    if (differences != 0) {
        printf("twin test: %d differences\n", differences);
        return 1;
    }
    printf(
        "twin test: passed: the PS1's code and the port's C agree on %d routines, %d of them GTE operations and %d "
        "divisions, over %u runs (%u map polygons, %u of them drawn; %u thread switches), and the reset goes back to "
        "the game loop\n",
        compared, operations, divisions, runs, map_polygons, map_linked, thread_switches);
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
