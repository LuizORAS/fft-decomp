/* A run's script (run.h): where the program stops, how many frames the game
 * may show, the buttons tapped on the first pad, the steps of a route as the
 * smoke's sessions take them, and the pictures it writes, each frame counted
 * at the game's VSync, on its thread. */
#include "run.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_surface.h>
#include <libetc.h>
#include <psyz.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loader.h"
#include "loader_table.h"
#include "memory.h"
#include "program.h"

/* The emulator's taps (tools/emulator.lua): frames a tap holds its button,
 * and from one tap to the next. */
#define TAP_HOLD   4
#define TAP_PERIOD 24
/* A menu walk's pauses (tools/emulator.lua): after a menu opens or a row is
 * chosen, and after each move of its cursor. */
#define MENU_SETTLE 40
#define MENU_STEP   16
/* The rows of the menus BATTLE shows (world_menu_entry_t in fft/menu.h):
 * 60 bytes a menu, the selected row a 16-bit word at 0x38. */
#define MENU_ENTRY_BYTES    60
#define MENU_SELECTED_INDEX 0x38
/* Wait, the turn menu's row the smoke's Orbonne session chooses. */
#define TURN_MENU_WAIT 2

#define STEPS     16
#define STEP_TAPS 8

/* A name of the game's link (globals.ld, native.c), with the system's prefix
 * of C names. */
#define PORT_STRING_(x) #x
#define PORT_STRING(x)  PORT_STRING_(x)
#define LINK_NAME(name) PORT_STRING(__USER_LABEL_PREFIX__) name

/* BATTLE's pointer to the menu table of its current scene, at its PS1
 * address. */
extern uint32_t battle_menu_tables __asm__(LINK_NAME("battle.g_menu_thread_menu_data"));

static char stop_name[96];
static unsigned int frame_limit;
static unsigned int first_frame;
static unsigned int taps[16];
static int tap_count;
static const char* shot_file;
static const char* shots_dir;

static const struct {
    const char* name;
    unsigned int mask;
} buttons[] = {
    { "start", PADstart },
    { "select", PADselect },
    { "up", PADLup },
    { "down", PADLdown },
    { "left", PADLleft },
    { "right", PADLright },
    { "cross", PADRdown },
    { "circle", PADRright },
    { "square", PADRleft },
    { "triangle", PADRup },
    { "l1", PADL1 },
    { "l2", PADL2 },
    { "r1", PADR1 },
    { "r2", PADR2 },
};

static unsigned int frame_now(void) {
    return Psyz_ClockFrames() - first_frame;
}

/* Whether `name`, a function row's name or MODULE.NAME, names row. */
static int names_row(const char* name, int row) {
    const char* dot = strchr(name, '.');
    const port_loader_row_t* r = &port_loader_rows[row];
    const char* module = port_loader_modules[r->module].id;
    if (dot) {
        return strncmp(name, module, (size_t)(dot - name)) == 0 && module[dot - name] == 0
            && strcmp(dot + 1, r->name) == 0;
    }
    return strcmp(name, r->name) == 0;
}

/* Writes a jmp rel32 to `to` over the first bytes of the function at `at`,
 * which it never runs then: the compiler aligns each function to 16 bytes,
 * so a shorter one is followed by padding. */
static int write_jump(uint8_t* at, void* to) {
    uint8_t jump[5];
    int32_t offset = (int32_t)((intptr_t)to - (intptr_t)(at + sizeof jump));
    jump[0] = 0xe9;
    memcpy(jump + 1, &offset, sizeof offset);
    return port_memory_write_code(at, jump, sizeof jump);
}

/* Where the game calls the function --stop-at names: its first bytes jump
 * here. */
static void reached(void) {
    char line[160];
    snprintf(line, sizeof line, "the game reaches %s at frame %u, where --stop-at stops it", stop_name, frame_now());
    port_trap(line);
}

int port_run_stop_at(const char* name) {
    int row, found = 0;
    snprintf(stop_name, sizeof stop_name, "%s", name);
    for (row = 0; row < port_loader_row_count; row++) {
        const port_loader_row_t* r = &port_loader_rows[row];
        const char* module = port_loader_modules[r->module].id;
        uint8_t* at;
        if (!names_row(name, row)) {
            continue;
        }
        at = (uint8_t*)(uintptr_t)port_loader_native(row);
        if (!at) {
            fprintf(stderr, "port: --stop-at: the port has no body for %s.%s yet\n", module, r->name);
            continue;
        }
        if (!write_jump(at, (void*)reached)) {
            fprintf(stderr, "port: --stop-at: the system refuses a write over %s.%s\n", module, r->name);
            return -1;
        }
        found++;
    }
    if (!found) {
        fprintf(stderr, "port: --stop-at: no function the port has a body for is %s\n", name);
        return -1;
    }
    return 0;
}

void port_run_set_frames(unsigned int frames) {
    frame_limit = frames;
}

void port_run_set_shot(const char* file) {
    shot_file = file;
}

static void write_shot(const char* file) {
    SDL_Surface* surface;
    unsigned char* rgb;
    int width, height;
    rgb = Psyz_VideoAllocCapturedFrame(&width, &height);
    if (!rgb) {
        fprintf(stderr, "port: %s: PSY-Z gives no picture\n", file);
        return;
    }
    surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGB24, rgb, width * 3);
    if (!surface || !SDL_SavePNG(surface, file)) {
        fprintf(stderr, "port: %s: %s\n", file, SDL_GetError());
    }
    SDL_DestroySurface(surface);
    free(rgb);
}

void port_run_shot(void) {
    if (shot_file) {
        write_shot(shot_file);
    }
}

/* The pad's mask of the button `name` (length bytes), or 0. */
static unsigned int button_mask(const char* name, size_t length) {
    int i;
    for (i = 0; i < (int)(sizeof buttons / sizeof buttons[0]); i++) {
        if (strlen(buttons[i].name) == length && strncmp(name, buttons[i].name, length) == 0) {
            return buttons[i].mask;
        }
    }
    return 0;
}

/* Reads a comma-separated list of buttons up to `end` into masks; returns
 * their count, or -1 on a name it does not know or one too many. */
static int read_buttons(const char* p, const char* end, unsigned int* masks, int max, const char* option) {
    int count = 0;
    while (p < end) {
        size_t length = strcspn(p, ",");
        unsigned int mask;
        if (p + length > end) {
            length = (size_t)(end - p);
        }
        mask = button_mask(p, length);
        if (!mask || count == max) {
            fprintf(stderr, "port: %s: %.*s is not a button of the pad, or one too many\n", option, (int)length, p);
            return -1;
        }
        masks[count++] = mask;
        p += length;
        if (p < end && *p == ',') {
            p++;
        }
    }
    return count;
}

int port_run_tap(const char* list) {
    tap_count = read_buttons(list, list + strlen(list), taps, (int)(sizeof taps / sizeof taps[0]), "--tap");
    return tap_count < 0 ? -1 : 0;
}

/* The hooks. A function's first bytes jump to a stub (hook_stub_N), which
 * keeps the stack pointer the function was entered with, saves the
 * registers and calls hook_hit; hook_hit puts the function's bytes back and
 * calls the hook's handler with the function's arguments, then the stub
 * gives the registers back and jumps to the function, which runs as it was
 * called. A hook the game may hit again is set again at the next frame. The
 * stubs are 32-bit x86's, whose arguments are the words above the return
 * address. */
#if !defined(__i386__)
#    error "the run's hooks are written for 32-bit x86"
#endif
enum { HOOK_STEP, HOOK_TURN_MENU, HOOK_EFFECT_REQUEST, HOOKS };
typedef struct {
    uint8_t* at;
    uint8_t saved[5];
    int set, again, set_next_frame;
    void (*on_hit)(uint32_t* arguments);
} hook_t;
static hook_t hooks[HOOKS];
void* port_run_hook_targets[HOOKS];
uint32_t port_run_hook_stack;
void port_run_hook_hit(int index);

#define HOOK_STUB(i)                                                                                                      \
    ".globl " LINK_NAME("port_run_hook_stub_" #i) "\n" LINK_NAME(                                                         \
        "port_run_hook_stub_" #i) ":\n"                                                                                   \
                                  "movl %esp, " LINK_NAME(                                                                \
                                      "port_run_hook_stack") "\n"                                                         \
                                                             "pushal\n"                                                   \
                                                             "movl %esp, %ebp\n"                                          \
                                                             "andl $-16, %esp\n"                                          \
                                                             "subl $12, %esp\n"                                           \
                                                             "pushl $" #i "\n"                                            \
                                                             "call " LINK_NAME(                                           \
                                                                 "port_run_hook_hit") "\n"                                \
                                                                                      "movl %ebp, %esp\n"                 \
                                                                                      "popal\n"                           \
                                                                                      "jmp *" LINK_NAME(                  \
                                                                                          "port_run_hook_targets") "+"    \
                                                                                                                   "4"    \
                                                                                                                   "*" #i \
                                                                                                                   "\n"
__asm__(".text\n" HOOK_STUB(0) HOOK_STUB(1) HOOK_STUB(2));
void port_run_hook_stub_0(void);
void port_run_hook_stub_1(void);
void port_run_hook_stub_2(void);
static void (*const hook_stubs[HOOKS])(void) = { port_run_hook_stub_0, port_run_hook_stub_1, port_run_hook_stub_2 };

static void hook_set(int i) {
    if (!write_jump(hooks[i].at, (void*)hook_stubs[i])) {
        fprintf(stderr, "port: the system refuses a write over the game's code\n");
        exit(2);
    }
    hooks[i].set = 1;
}

static void hook_clear(int i) {
    if (hooks[i].set) {
        port_memory_write_code(hooks[i].at, hooks[i].saved, sizeof hooks[i].saved);
        hooks[i].set = 0;
    }
}

void port_run_hook_hit(int i) {
    hook_clear(i);
    hooks[i].set_next_frame = hooks[i].again;
    hooks[i].on_hit((uint32_t*)(uintptr_t)(port_run_hook_stack + 4));
}

/* The code of the one function `name` names, a function row's name or
 * MODULE.NAME; NULL, with the reason printed, when none or several do. */
static uint8_t* function_named(const char* name, const char* option) {
    int row, found = -1;
    for (row = 0; row < port_loader_row_count; row++) {
        if (names_row(name, row)) {
            if (found >= 0) {
                fprintf(stderr, "port: %s: several functions are %s; give MODULE.NAME\n", option, name);
                return NULL;
            }
            found = row;
        }
    }
    if (found < 0 || !port_loader_native(found)) {
        fprintf(stderr, "port: %s: no function the port has a body for is %s\n", option, name);
        return NULL;
    }
    return (uint8_t*)(uintptr_t)port_loader_native(found);
}

static void hook(int i, uint8_t* at, int again, void (*on_hit)(uint32_t*)) {
    hook_clear(i);
    hooks[i].at = at;
    port_run_hook_targets[i] = at;
    memcpy(hooks[i].saved, at, sizeof hooks[i].saved);
    hooks[i].again = again;
    hooks[i].set_next_frame = 0;
    hooks[i].on_hit = on_hit;
    hook_set(i);
}

/* The route's steps, as tools/smoke.lua takes its checkpoints: from the
 * step's first frame the pad taps its buttons until the game calls its
 * function, then is released for its frames; then the step's picture, and
 * the next step. */
typedef struct {
    char function[96];
    uint8_t* code;
    unsigned int taps[STEP_TAPS];
    int tap_count;
    unsigned int frames;
} step_t;
static step_t steps[STEPS];
static int step_count, step;
static unsigned int step_first_frame, step_end;
static int step_reached;

/* The pad's moves of a menu walk, each a button held TAP_HOLD frames of its
 * frames (0: none). */
static struct {
    unsigned int button, frames;
} moves[2];
static int move_count;
static unsigned int move_first_frame;

/* --battle-wait: the turn menu (its id) and its table, while the pad walks
 * it to Wait. */
static int battle_wait, walk_menu = -1;
static uint32_t walk_entries;
/* --battle-effect: the ability whose effect the first request plays. */
static int battle_effect = -1;

int port_run_add_step(const char* text) {
    const char* buttons_at = strchr(text, ':');
    const char* frames_at = buttons_at ? strchr(buttons_at + 1, ':') : NULL;
    step_t* s = &steps[step_count];
    char* end;
    unsigned long frames;
    if (!frames_at || step_count == STEPS || (size_t)(buttons_at - text) >= sizeof s->function) {
        fprintf(stderr, "port: --step: %s is not FUNCTION:BUTTONS:FRAMES, or one step too many\n", text);
        return -1;
    }
    frames = strtoul(frames_at + 1, &end, 10);
    if (*end || frames_at[1] == '\0') {
        fprintf(stderr, "port: --step: %s does not end in its frames\n", text);
        return -1;
    }
    memcpy(s->function, text, (size_t)(buttons_at - text));
    s->function[buttons_at - text] = '\0';
    s->tap_count = read_buttons(buttons_at + 1, frames_at, s->taps, STEP_TAPS, "--step");
    if (s->tap_count < 0) {
        return -1;
    }
    if (s->function[0] && !(s->code = function_named(s->function, "--step"))) {
        return -1;
    }
    s->frames = (unsigned int)frames;
    step_count++;
    return 0;
}

void port_run_set_shots(const char* dir) {
    shots_dir = dir;
}

void port_run_set_battle_wait(void) {
    battle_wait = 1;
}

int port_run_set_battle_effect(const char* ability) {
    char* end;
    unsigned long id = strtoul(ability, &end, 0);
    if (*end || ability[0] == '\0' || id > 0x1ff) {
        fprintf(stderr, "port: --battle-effect: %s is not an ability's id\n", ability);
        return -1;
    }
    battle_effect = (int)id;
    return 0;
}

static void step_hit(uint32_t* arguments) {
    (void)arguments;
    step_reached = 1;
    step_end = frame_now() + steps[step].frames;
    fprintf(stderr, "port: step %d: the game reaches %s at frame %u\n", step + 1, steps[step].function, frame_now());
}

static void step_start(void) {
    step_first_frame = frame_now();
    step_reached = 0;
    if (steps[step].code) {
        hook(HOOK_STEP, steps[step].code, 0, step_hit);
    } else {
        step_reached = 1;
        step_end = step_first_frame + steps[step].frames;
    }
}

/* The turn menu of a player's unit opens (its id, the first argument): the
 * pad waits for it to settle, then walks it to Wait. */
static void turn_menu_hit(uint32_t* arguments) {
    walk_menu = (int)arguments[0];
    walk_entries = battle_menu_tables;
    moves[0].button = 0;
    moves[0].frames = MENU_SETTLE;
    move_count = 1;
    move_first_frame = frame_now();
}

/* The first effect request (its ability, the second argument) plays
 * battle_effect's effect, as the smoke's Orbonne session plays Cure 4's to
 * run an effect file's code; the action keeps its own result. */
static void effect_request_hit(uint32_t* arguments) {
    fprintf(stderr, "port: the effect request of ability 0x%03x plays ability 0x%03x's at frame %u\n",
        (unsigned int)arguments[1], (unsigned int)battle_effect, frame_now());
    arguments[1] = (uint32_t)battle_effect;
}

/* The buttons the route holds this frame. */
static unsigned int route_pad(unsigned int frame) {
    int i;
    for (i = 0; i < HOOKS; i++) {
        if (hooks[i].set_next_frame) {
            hooks[i].set_next_frame = 0;
            hook_set(i);
        }
    }
    if (step < step_count && step_reached) {
        if (frame >= step_end) {
            if (shots_dir) {
                char file[512];
                snprintf(file, sizeof file, "%s/step-%02d.png", shots_dir, step + 1);
                write_shot(file);
            }
            if (++step == step_count) {
                char line[96];
                snprintf(line, sizeof line, "the route's last step ends at frame %u", frame);
                port_trap(line);
            }
            step_start();
        }
        return 0;
    }
    if (move_count) {
        unsigned int tick = frame - move_first_frame;
        unsigned int held = tick < TAP_HOLD ? moves[0].button : 0;
        if (tick >= moves[0].frames) {
            moves[0] = moves[1];
            move_count--;
            move_first_frame = frame + 1;
        }
        return held;
    }
    if (walk_menu >= 0) {
        uintptr_t at = walk_entries + (uint32_t)walk_menu * MENU_ENTRY_BYTES + MENU_SELECTED_INDEX;
        int16_t row = *(const int16_t*)at;
        move_count = 1;
        move_first_frame = frame;
        if (row != TURN_MENU_WAIT) {
            moves[0].button = row < TURN_MENU_WAIT ? PADLdown : PADLup;
            moves[0].frames = MENU_STEP;
        } else {
            fprintf(stderr, "port: the turn menu %d chooses Wait at frame %u\n", walk_menu, frame);
            moves[0].button = PADRright;
            moves[0].frames = MENU_SETTLE;
            walk_menu = -1;
        }
        return 0;
    }
    if (step < step_count && steps[step].tap_count) {
        unsigned int tick = frame - step_first_frame;
        return tick % TAP_PERIOD < TAP_HOLD ? steps[step].taps[tick / TAP_PERIOD % steps[step].tap_count] : 0;
    }
    return 0;
}

/* Each VSync of the game, before the pad is read: the frame's taps, or the
 * end of the run. */
static void on_vsync(void) {
    unsigned int frame = frame_now();
    unsigned int pressed = 0;
    if (frame_limit && frame >= frame_limit) {
        if (stop_name[0]) {
            fprintf(stderr, "port: the game shows %u frames without reaching %s, the run's limit (--frames)\n", frame,
                stop_name);
        } else if (step < step_count) {
            fprintf(stderr, "port: the game shows %u frames before step %d ends, the run's limit (--frames)\n", frame,
                step + 1);
        } else {
            fprintf(stderr, "port: the game shows %u frames, the run's limit (--frames)\n", frame);
        }
        port_run_shot();
        exit(5);
    }
    if (step_count || battle_wait || battle_effect >= 0) {
        pressed = route_pad(frame);
    } else if (tap_count) {
        pressed = frame % TAP_PERIOD < TAP_HOLD ? taps[frame / TAP_PERIOD % tap_count] : 0;
    } else {
        return;
    }
    {
        char pad[4];
        pad[0] = 0x00;
        pad[1] = (char)PSYZ_CTRL_DIGITAL_PAD;
        pad[2] = (char)~(pressed >> 8);
        pad[3] = (char)~pressed;
        Psyz_PadsSet(0, pad, sizeof pad);
    }
}

int port_run_start(void) {
    first_frame = Psyz_ClockFrames();
    if (battle_wait || battle_effect >= 0) {
        uint8_t* turn_menu = function_named("battle.battle_menu_build_idle_action_menu", "--battle-wait");
        uint8_t* request = function_named("battle.battle_effect_request_ability_effect", "--battle-effect");
        if (!turn_menu || !request) {
            return -1;
        }
        if (battle_wait) {
            hook(HOOK_TURN_MENU, turn_menu, 1, turn_menu_hit);
        }
        if (battle_effect >= 0) {
            hook(HOOK_EFFECT_REQUEST, request, 0, effect_request_hit);
        }
    }
    if (step_count) {
        step_start();
    }
    Psyz_SetVSyncCb(on_vsync);
    return 0;
}
