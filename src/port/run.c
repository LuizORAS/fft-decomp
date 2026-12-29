/* A run's script (run.h): where the program stops, how many frames the game
 * may show, the buttons tapped on the first pad, the steps of a route as the
 * smoke's sessions take them, the settings it changes on the way and the
 * pictures it writes, each frame counted at the game's VSync, on its thread. */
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
#include "settings.h"

/* The emulator's taps (tools/emulator.lua): frames a tap holds its button,
 * and from one tap to the next. */
#define TAP_HOLD   4
#define TAP_PERIOD 24
/* A menu walk's pauses (tools/emulator.lua): after a menu opens or a row is
 * chosen, and after each move of its cursor. */
#define MENU_SETTLE 40
#define MENU_STEP   16
/* The rows of the menus BATTLE and WORLD show (world_menu_entry_t in
 * fft/menu.h): 60 bytes a menu, the selected row a 16-bit word at 0x38. */
#define MENU_ENTRY_BYTES    60
#define MENU_SELECTED_INDEX 0x38
/* The deployment's 5x5 grid of tiles, a tile without a unit, the presses
 * the smoke gives a deployment at most, and the squad's unit limit
 * (attack_deployment_squad_data_t.unit_limit, in fft/event_attack.h). */
#define DEPLOY_COLUMNS          5
#define DEPLOY_TILES            25
#define DEPLOY_NO_UNIT          0xff
#define DEPLOY_PRESSES          80
#define DEPLOY_SQUAD_UNIT_LIMIT 8
/* The frames the world map's cursor stays free before Triangle opens WORLD's
 * menu (tools/emulator.lua). */
#define MAP_SETTLE 60

#define STEPS     16
#define STEP_TAPS 8
#define SETTINGS  64

/* A name of the game's link (globals.ld, native.c), with the system's prefix
 * of C names. */
#define PORT_STRING_(x) #x
#define PORT_STRING(x)  PORT_STRING_(x)
#define LINK_NAME(name) PORT_STRING(__USER_LABEL_PREFIX__) name

/* BATTLE's and WORLD's pointers to the menu table of their current scene,
 * at their PS1 addresses. */
extern uint32_t battle_menu_tables __asm__(LINK_NAME("battle.g_menu_thread_menu_data"));
extern uint32_t world_menu_tables __asm__(LINK_NAME("world.g_menu_thread_menu_data"));
/* What ATTACK.OUT's deployment screen shows: the units on the grid and the
 * tiles they may take, the cursor's column and row, the roster unit it
 * selects, the units deployed and those that could be, and the squad's
 * record (a PS1 address). */
extern uint8_t attack_deploy_roster_id_by_tile[DEPLOY_TILES] __asm__(LINK_NAME("g_attack_deploy_roster_id_by_tile"));
extern uint8_t attack_deploy_valid_tiles[DEPLOY_TILES] __asm__(LINK_NAME("g_attack_deploy_valid_tiles"));
extern int32_t attack_deploy_cursor_column __asm__(LINK_NAME("g_attack_deploy_cursor_column"));
extern int32_t attack_deploy_cursor_row __asm__(LINK_NAME("g_attack_deploy_cursor_row"));
extern int32_t attack_deploy_selected_roster_index __asm__(LINK_NAME("g_attack_deploy_selected_roster_index"));
extern int32_t attack_deploy_deployed_unit_count __asm__(LINK_NAME("g_attack_deploy_deployed_unit_count"));
extern int32_t attack_deploy_fieldable_unit_count __asm__(LINK_NAME("g_attack_deploy_fieldable_unit_count"));
extern uint32_t attack_deploy_current_squad_data __asm__(LINK_NAME("g_attack_deploy_current_squad_data"));

static char stop_name[96];
static unsigned int frame_limit;
static unsigned int first_frame;
static unsigned int taps[16];
static int tap_count;
static const char* shot_file;
static const char* shots_dir;
/* --set-at: the settings the run changes, each at a frame or, with a step's
 * number, when that step ends; taken once. */
static struct {
    unsigned int frame;
    int step;
    const char* setting;
} settings[SETTINGS];
static int setting_count;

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
 * saves the registers and calls hook_hit; hook_hit puts the function's bytes
 * back and calls the hook's handler with the function's arguments, then the
 * stub gives the registers back and jumps to the function, which runs as it
 * was called. A hook the game may hit again is set again at the next frame.
 * The arguments are the words above the return address on 32-bit x86 and the
 * first six registers of the System V ABI on x86-64, where the stub saves
 * them, a word each. */
enum { HOOK_STEP, HOOK_TURN_MENU, HOOK_EFFECT_REQUEST, HOOK_DEPLOY, HOOK_MAP_CURSOR, HOOKS };
typedef struct {
    uint8_t* at;
    uint8_t saved[5];
    int set, again, set_next_frame;
    void (*on_hit)(uintptr_t* arguments);
} hook_t;
static hook_t hooks[HOOKS];
void* port_run_hook_targets[HOOKS];
void port_run_hook_hit(int index, uintptr_t* arguments);

/* clang-format off */
#if defined(__x86_64__)
/* The stub calls hook_hit with the host's calling convention. */
#    ifdef _WIN32
#        define HOOK_CALL(i) "movl $" #i ", %ecx\n" "movq %rsp, %rdx\n" "andq $-16, %rsp\n" "subq $32, %rsp\n"
#    else
#        define HOOK_CALL(i) "movl $" #i ", %edi\n" "movq %rsp, %rsi\n" "andq $-16, %rsp\n"
#    endif
#    define HOOK_STUB(i)                                          \
        ".globl port_run_hook_stub_" #i "\n"                      \
        "port_run_hook_stub_" #i ":\n"                            \
        "pushq %rbp\n"                                            \
        "movq %rsp, %rbp\n"                                       \
        "pushq %r9\n"                                             \
        "pushq %r8\n"                                             \
        "pushq %rcx\n"                                            \
        "pushq %rdx\n"                                            \
        "pushq %rsi\n"                                            \
        "pushq %rdi\n"                                            \
        HOOK_CALL(i)                                              \
        "call port_run_hook_hit\n"                                \
        "leaq -48(%rbp), %rsp\n"                                  \
        "popq %rdi\n"                                             \
        "popq %rsi\n"                                             \
        "popq %rdx\n"                                             \
        "popq %rcx\n"                                             \
        "popq %r8\n"                                              \
        "popq %r9\n"                                              \
        "popq %rbp\n"                                             \
        "jmp *port_run_hook_targets+8*" #i "(%rip)\n"
#elif defined(__i386__)
#    define HOOK_STUB(i)                                          \
        ".globl " LINK_NAME("port_run_hook_stub_" #i) "\n"        \
        LINK_NAME("port_run_hook_stub_" #i) ":\n"                 \
        "pushal\n"                                                \
        "movl %esp, %ebp\n"                                       \
        "leal 36(%esp), %eax\n"                                   \
        "andl $-16, %esp\n"                                       \
        "subl $8, %esp\n"                                         \
        "pushl %eax\n"                                            \
        "pushl $" #i "\n"                                         \
        "call " LINK_NAME("port_run_hook_hit") "\n"               \
        "movl %ebp, %esp\n"                                       \
        "popal\n"                                                 \
        "jmp *" LINK_NAME("port_run_hook_targets") "+4*" #i "\n"
#else
#    error "the run's hooks are written for 32-bit x86 and for x86-64's System V ABI"
#endif
/* clang-format on */
__asm__(".text\n" HOOK_STUB(0) HOOK_STUB(1) HOOK_STUB(2) HOOK_STUB(3) HOOK_STUB(4));
void port_run_hook_stub_0(void);
void port_run_hook_stub_1(void);
void port_run_hook_stub_2(void);
void port_run_hook_stub_3(void);
void port_run_hook_stub_4(void);
static void (*const hook_stubs[HOOKS])(void)
    = { port_run_hook_stub_0, port_run_hook_stub_1, port_run_hook_stub_2, port_run_hook_stub_3, port_run_hook_stub_4 };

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

void port_run_hook_hit(int i, uintptr_t* arguments) {
    hook_clear(i);
    hooks[i].set_next_frame = hooks[i].again;
    hooks[i].on_hit(arguments);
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

static void hook(int i, uint8_t* at, int again, void (*on_hit)(uintptr_t*)) {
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

/* A menu walk (tools/emulator.lua): the rows it chooses in turn, each in a
 * menu of the scene's table (TURN_MENU: the turn menu that opened). */
#define TURN_MENU (-1)
typedef struct {
    int menu, row;
    const char* name;
} walk_target_t;
/* --battle-wait: Wait, as the smoke's Orbonne session chooses. */
static const walk_target_t walk_wait[] = { { TURN_MENU, 2, "Wait" } };
/* --battle-auto: Auto-battle, then Save fading life (row 3 of the
 * Auto-battle menu, id 1), as its Gariland battle chooses. */
static const walk_target_t walk_auto[] = { { TURN_MENU, 4, "Auto-battle" }, { 1, 3, "Save fading life" } };
/* --world-formation: Formation, in WORLD's menu (id 4). */
static const walk_target_t walk_formation[] = { { 4, 1, "Formation" } };
/* The turn menus' plan; the walk under way, its next row, the turn menu's
 * id and the scene's table (0 until its first move reads it). */
static const walk_target_t* turn_plan;
static int turn_plan_length;
static const walk_target_t* walk_plan;
static int walk_length, walk_index, walk_turn_menu;
static uint32_t walk_entries;
static const uint32_t* walk_tables;
/* --battle-effect: the ability whose effect the first request plays. */
static int battle_effect = -1;
/* --battle-deploy: the deployment screen is up and the pad fills its squad;
 * the presses so far, and the unit and count its last Circle placed. */
static int battle_deploy, deploy_active, deploy_presses, deploy_circled = -1, deploy_circled_count;
/* --world-formation: 1 once the world map's cursor first runs, 2 once
 * Triangle opened WORLD's menu, 3 once the step that waited for its choice
 * ends; the frame the cursor last ran and the frames it has stayed free. */
static int world_formation, map_state;
static unsigned int map_seen_frame, map_free;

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

int port_run_add_setting(const char* text) {
    const char* colon = strchr(text, ':');
    int at_step = strncmp(text, "step", 4) == 0;
    const char* digits = at_step ? text + 4 : text;
    unsigned long at;
    char* end;

    at = strtoul(digits, &end, 10);
    if (!colon || end != colon || end == digits || *digits == '-' || (at_step && (at == 0 || at > STEPS))
        || setting_count == SETTINGS) {
        fprintf(stderr, "port: --set-at: %s is not FRAME:NAME=on or stepN:NAME=on, or one too many\n", text);
        return -1;
    }
    if (!port_settings_check(colon + 1)) {
        return -1;
    }
    settings[setting_count].frame = at_step ? 0 : (unsigned int)at;
    settings[setting_count].step = at_step ? (int)at : 0;
    settings[setting_count].setting = colon + 1;
    setting_count++;
    return 0;
}

/* Takes the settings of a frame, or of the step that ended, and says when. */
static void take_settings(unsigned int frame, int ended_step) {
    int i;
    for (i = 0; i < setting_count; i++) {
        if (settings[i].setting && settings[i].step == ended_step && (ended_step || frame >= settings[i].frame)) {
            fprintf(stderr, "port: at frame %u the run changes a setting\n", frame);
            port_settings_set(settings[i].setting);
            settings[i].setting = NULL;
        }
    }
}

static int set_turn_plan(const walk_target_t* plan, int length) {
    if (turn_plan) {
        fprintf(stderr, "port: --battle-wait and --battle-auto each choose the turn menus' rows\n");
        return -1;
    }
    turn_plan = plan;
    turn_plan_length = length;
    return 0;
}

int port_run_set_battle_wait(void) {
    return set_turn_plan(walk_wait, (int)(sizeof walk_wait / sizeof walk_wait[0]));
}

int port_run_set_battle_auto(void) {
    return set_turn_plan(walk_auto, (int)(sizeof walk_auto / sizeof walk_auto[0]));
}

void port_run_set_battle_deploy(void) {
    battle_deploy = 1;
}

void port_run_set_world_formation(void) {
    world_formation = 1;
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

static void step_hit(uintptr_t* arguments) {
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

/* A walk of plan begins: the pad waits for its menu to settle. */
static void walk_start(const walk_target_t* plan, int length, const uint32_t* tables) {
    walk_plan = plan;
    walk_length = length;
    walk_index = 0;
    walk_tables = tables;
    walk_entries = 0;
    moves[0].button = 0;
    moves[0].frames = MENU_SETTLE;
    move_count = 1;
    move_first_frame = frame_now();
}

/* The turn menu of a player's unit opens (its id, the first argument): the
 * pad waits for it to settle, then walks the turn plan. */
static void turn_menu_hit(uintptr_t* arguments) {
    walk_turn_menu = (int)arguments[0];
    walk_start(turn_plan, turn_plan_length, &battle_menu_tables);
    walk_entries = battle_menu_tables;
}

/* The deployment's render thread starts once its screen is up: the pad fills
 * the squad, once the route goes on. */
static void deploy_hit(uintptr_t* arguments) {
    (void)arguments;
    deploy_active = 1;
    deploy_presses = 0;
    deploy_circled = -1;
}

/* The world map's cursor runs this frame: it is free. */
static void map_cursor_hit(uintptr_t* arguments) {
    (void)arguments;
    map_seen_frame = frame_now();
    if (map_state == 0) {
        map_state = 1;
    }
}

/* One press of the deployment, as tools/emulator.lua's deployStep: R1 selects
 * the next roster unit while the selected one is on the grid (or could not
 * join), the d-pad walks the cursor to an empty valid tile (Left and Up raise
 * the column and the row), Circle places the unit; once the squad is full,
 * Start and Circle begin the battle. */
static void deploy_step(unsigned int frame) {
    int32_t count = attack_deploy_deployed_unit_count;
    int32_t selected = attack_deploy_selected_roster_index;
    int32_t limit = *(const uint8_t*)(uintptr_t)(attack_deploy_current_squad_data + DEPLOY_SQUAD_UNIT_LIMIT);
    int placed = 0, refused, target = -1, tile;
    move_count = 1;
    move_first_frame = frame;
    if (count >= limit || count >= attack_deploy_fieldable_unit_count || ++deploy_presses > DEPLOY_PRESSES) {
        fprintf(stderr, "port: the deployment begins the battle with %d units at frame %u\n", (int)count, frame);
        deploy_active = 0;
        moves[0].button = PADstart;
        moves[0].frames = MENU_SETTLE;
        moves[1].button = PADRright;
        moves[1].frames = MENU_SETTLE;
        move_count = 2;
        return;
    }
    for (tile = 0; tile < DEPLOY_TILES; tile++) {
        int unit = attack_deploy_roster_id_by_tile[tile];
        if (unit == selected) {
            placed = 1;
        }
        if (target < 0 && unit == DEPLOY_NO_UNIT && attack_deploy_valid_tiles[tile] != 0) {
            target = tile;
        }
    }
    /* The last Circle left this unit off the grid: it cannot join. */
    refused = deploy_circled == selected && deploy_circled_count == count;
    deploy_circled = -1;
    moves[0].frames = MENU_STEP;
    if (placed || refused || target < 0) {
        moves[0].button = PADR1;
        moves[0].frames = MENU_SETTLE;
    } else if (attack_deploy_cursor_column < target % DEPLOY_COLUMNS) {
        moves[0].button = PADLleft;
    } else if (attack_deploy_cursor_column > target % DEPLOY_COLUMNS) {
        moves[0].button = PADLright;
    } else if (attack_deploy_cursor_row < target / DEPLOY_COLUMNS) {
        moves[0].button = PADLup;
    } else if (attack_deploy_cursor_row > target / DEPLOY_COLUMNS) {
        moves[0].button = PADLdown;
    } else {
        deploy_circled = (int)selected;
        deploy_circled_count = (int)count;
        moves[0].button = PADRright;
        moves[0].frames = MENU_SETTLE;
    }
}

/* One move of a walk, as tools/emulator.lua's walkStep: Down or Up until the
 * menu's cursor is on the row, then Circle, which opens the next menu of the
 * plan. A walk that starts with its menu still opening reads the scene's
 * table when it first moves. */
static void walk_step(unsigned int frame) {
    const walk_target_t* target = &walk_plan[walk_index];
    int menu = target->menu == TURN_MENU ? walk_turn_menu : target->menu;
    uintptr_t at;
    int16_t row;
    if (!walk_entries) {
        walk_entries = *walk_tables;
    }
    at = walk_entries + (uint32_t)menu * MENU_ENTRY_BYTES + MENU_SELECTED_INDEX;
    row = *(const int16_t*)at;
    move_count = 1;
    move_first_frame = frame;
    if (row != target->row) {
        moves[0].button = row < target->row ? PADLdown : PADLup;
        moves[0].frames = MENU_STEP;
    } else {
        fprintf(stderr, "port: menu %d chooses %s at frame %u\n", menu, target->name, frame);
        moves[0].button = PADRright;
        moves[0].frames = MENU_SETTLE;
        if (++walk_index == walk_length) {
            walk_plan = NULL;
        }
    }
}

/* The first effect request (its ability, the second argument) plays
 * battle_effect's effect, as the smoke's Orbonne session plays Cure 4's to
 * run an effect file's code; the action keeps its own result. */
static void effect_request_hit(uintptr_t* arguments) {
    fprintf(stderr, "port: the effect request of ability 0x%03x plays ability 0x%03x's at frame %u\n",
        (unsigned int)arguments[1], (unsigned int)battle_effect, frame_now());
    arguments[1] = (uintptr_t)battle_effect;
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
            take_settings(frame, step + 1);
            if (map_state == 2) {
                map_state = 3;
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
    if (deploy_active) {
        deploy_step(frame);
        return 0;
    }
    /* The world map's cursor free for MAP_SETTLE frames: Triangle opens
     * WORLD's menu and the walk chooses Formation. While it is not, the
     * step's taps close the map's messages. */
    if (map_state == 1 && frame - map_seen_frame <= 1) {
        if (++map_free >= MAP_SETTLE) {
            fprintf(stderr, "port: the world map's cursor is free: Triangle opens the menu at frame %u\n", frame);
            map_state = 2;
            walk_start(walk_formation, (int)(sizeof walk_formation / sizeof walk_formation[0]), &world_menu_tables);
            moves[0].button = PADRup;
        }
        return 0;
    }
    map_free = 0;
    if (walk_plan) {
        walk_step(frame);
        return 0;
    }
    if (map_state == 2) {
        return 0; /* the walk took the menu: no more taps */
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
    take_settings(frame, 0);
    if (step_count || turn_plan || battle_effect >= 0 || battle_deploy || world_formation) {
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
    if (turn_plan || battle_effect >= 0 || battle_deploy || world_formation) {
        uint8_t* turn_menu = function_named("battle.battle_menu_build_idle_action_menu", "--battle-wait");
        uint8_t* request = function_named("battle.battle_effect_request_ability_effect", "--battle-effect");
        uint8_t* deploy = function_named("event-attack.attack_deploy_run_render_thread", "--battle-deploy");
        uint8_t* map_cursor = function_named("wldcore.wldcore_menu_step_map_cursor_level", "--world-formation");
        if (!turn_menu || !request || !deploy || !map_cursor) {
            return -1;
        }
        if (turn_plan) {
            hook(HOOK_TURN_MENU, turn_menu, 1, turn_menu_hit);
        }
        if (battle_effect >= 0) {
            hook(HOOK_EFFECT_REQUEST, request, 0, effect_request_hit);
        }
        if (battle_deploy) {
            hook(HOOK_DEPLOY, deploy, 1, deploy_hit);
        }
        if (world_formation) {
            hook(HOOK_MAP_CURSOR, map_cursor, 1, map_cursor_hit);
        }
    }
    if (step_count) {
        step_start();
    }
    Psyz_SetVSyncCb(on_vsync);
    return 0;
}
