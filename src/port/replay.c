/* The replay of an emulator's trace (replay.h). The game runs as on the
 * counted clock, except that nothing comes due by itself (PSY-Z's replay
 * clock): each vertical blank, sound tick, sector and end of the MDEC
 * output's transfer comes where events.txt has it, before the game's call
 * that follows it there, or, inside a call whose return the trace has (a
 * driver entry, a CD command), before that return. Each call the trace
 * records is hooked over its first bytes, as run.c hooks a route's
 * functions: a call from the game's code must be the trace's next, of the
 * same kind and from the same function, and gets what the console gave there
 * (the pad, VSync's counts, the CD's polls and commands); a call from a
 * library's code, or from inside the sound driver, is passed on, as the
 * trace leaves those out. The first call that differs ends the run and says
 * where. At each wait the game's RAM and scratchpad go to ram.bin, in make
 * trace's form, for make port-replay's comparison. The hooks are written for
 * 32-bit x86. */
#include "replay.h"

#include <psyz/clock.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "changes.h"
#include "loader.h"
#include "loader_table.h"
#include "memory.h"
#include "program.h"
#include "run.h"

#define PORT_STRING_(x) #x
#define PORT_STRING(x)  PORT_STRING_(x)
#define LINK_NAME(name) PORT_STRING(__USER_LABEL_PREFIX__) name

#define RAM_BASE      0x80000000u
#define RAM_WORDS     (0x200000 / 4)
#define SCRATCH_BASE  0x1f800000u
#define SCRATCH_WORDS (0x400 / 4)
#define RECORD_MAGIC  0x4d415246u /* 'FRAM' */
#define CD_DATA_READY 1           /* CdlDataReady: CdReady found a sector */

/* The functions the replay hooks: PSY-Z's, by their link names, and the
 * rows of MAIN the port compiles (LIBCD's stream and the sound driver). */
extern char replay_psyz_VSync[] __asm__(LINK_NAME("VSync"));
extern char replay_psyz_PadRead[] __asm__(LINK_NAME("PadRead"));
extern char replay_psyz_rand[] __asm__(LINK_NAME("rand"));
extern char replay_psyz_srand[] __asm__(LINK_NAME("srand"));
extern char replay_psyz_CdSync[] __asm__(LINK_NAME("CdSync"));
extern char replay_psyz_CdReady[] __asm__(LINK_NAME("CdReady"));
extern char replay_psyz_CdReadSync[] __asm__(LINK_NAME("CdReadSync"));
extern char replay_psyz_CdRead[] __asm__(LINK_NAME("CdRead"));
extern char replay_psyz_CdControl[] __asm__(LINK_NAME("CdControl"));
extern char replay_psyz_CdControlF[] __asm__(LINK_NAME("CdControlF"));
extern char replay_psyz_CdControlB[] __asm__(LINK_NAME("CdControlB"));

enum {
    HOOK_VSYNC,
    HOOK_PAD_READ,
    HOOK_RAND,
    HOOK_SRAND,
    HOOK_CD_SYNC,
    HOOK_CD_READY,
    HOOK_CD_READ_SYNC,
    HOOK_CD_READ,
    HOOK_CD_CONTROL,
    HOOK_CD_CONTROL_F,
    HOOK_CD_CONTROL_B,
    HOOK_CD_READ2,
    HOOK_ST_GET_NEXT,
    HOOK_ST_CD_INTERRUPT,
    HOOK_ST_UNSET_RING,
    HOOK_DRIVER, /* the sound driver's entries, as tools/trace.lua lists them */
    DRIVER_ENTRIES = 27,
    HOOKS = HOOK_DRIVER + DRIVER_ENTRIES,
};
#define STUBS 48

static const char* const driver_entries[DRIVER_ENTRIES] = {
    "suzuki_smd_create_music",
    "suzuki_smd_is_music_playing",
    "suzuki_smd_reset_music",
    "suzuki_smd_set_balance_shift",
    "suzuki_smd_set_music_volume",
    "suzuki_smd_set_pitch_shift",
    "suzuki_smd_set_tempo_scale",
    "suzuki_smd_stop_music",
    "suzuki_smd_unload_music",
    "suzuki_sound_append_resource",
    "suzuki_sound_get_type",
    "suzuki_sound_init",
    "suzuki_sound_load_waveset",
    "suzuki_sound_play_2_sfx",
    "suzuki_sound_play_4_sfx",
    "suzuki_sound_play_background_sfx",
    "suzuki_sound_play_direct_sfx",
    "suzuki_sound_play_sfx",
    "suzuki_sound_put_type",
    "suzuki_sound_quit",
    "suzuki_sound_remove_resource",
    "suzuki_sound_set_cd_volume",
    "suzuki_sound_set_master_volume",
    "suzuki_sound_set_sfx_volume",
    "suzuki_sound_set_type",
    "suzuki_sound_stop_all_sfx",
    "suzuki_sound_stop_sfx_channels",
};

typedef struct {
    const char* name;
    uint8_t* at;
    uint8_t saved[5];
} hook_t;
static hook_t hooks[HOOKS];

/* Each hook's first bytes jump to its stub, a call of the common entry, 8
 * bytes apart: the return address the call pushes says which hook. The
 * common entry asks port_replay_enter, with the stack's words (that return
 * address, the caller's, the arguments) after the saved registers, whether to
 * return at once (the value it put in the saved eax) or to run the function
 * (port_replay_jump), whose return then comes to port_replay_return. */
extern const uint8_t port_replay_stubs[];
extern const uint8_t port_replay_return[];
uint32_t port_replay_jump;
int port_replay_enter(uint32_t* slot);
void port_replay_leave(uint32_t* slot);
/* clang-format off: one instruction a line */
__asm__(
    ".text\n"
    ".p2align 4\n"
    ".globl " LINK_NAME("port_replay_stubs") "\n" LINK_NAME(
        "port_replay_stubs") ":\n"
                             ".rept " PORT_STRING(
                                 STUBS) "\n"
                                        ".p2align 3\n"
                                        "call " LINK_NAME(
                                            "port_replay_common") "\n"
                                                                  ".endr\n" LINK_NAME(
                                                                      "port_replay_common") ":\n"
                                                                                            "pushal\n"
                                                                                            "movl %esp, %ebp\n"
                                                                                            "leal 32(%esp), %eax\n"
                                                                                            "andl $-16, %esp\n"
                                                                                            "subl $12, %esp\n"
                                                                                            "pushl %eax\n"
                                                                                            "call " LINK_NAME(
                                                                                                "port_replay_enter") "\n"
                                                                                                                     "m"
                                                                                                                     "o"
                                                                                                                     "v"
                                                                                                                     "l"
                                                                                                                     " "
                                                                                                                     "%"
                                                                                                                     "e"
                                                                                                                     "b"
                                                                                                                     "p"
                                                                                                                     ","
                                                                                                                     " "
                                                                                                                     "%"
                                                                                                                     "e"
                                                                                                                     "s"
                                                                                                                     "p"
                                                                                                                     "\n"
                                                                                                                     "t"
                                                                                                                     "e"
                                                                                                                     "s"
                                                                                                                     "t"
                                                                                                                     "l"
                                                                                                                     " "
                                                                                                                     "%"
                                                                                                                     "e"
                                                                                                                     "a"
                                                                                                                     "x"
                                                                                                                     ","
                                                                                                                     " "
                                                                                                                     "%"
                                                                                                                     "e"
                                                                                                                     "a"
                                                                                                                     "x"
                                                                                                                     "\n"
                                                                                                                     "p"
                                                                                                                     "o"
                                                                                                                     "p"
                                                                                                                     "a"
                                                                                                                     "l"
                                                                                                                     "\n"
                                                                                                                     "l"
                                                                                                                     "e"
                                                                                                                     "a"
                                                                                                                     "l"
                                                                                                                     " "
                                                                                                                     "4"
                                                                                                                     "("
                                                                                                                     "%"
                                                                                                                     "e"
                                                                                                                     "s"
                                                                                                                     "p"
                                                                                                                     ")"
                                                                                                                     ","
                                                                                                                     " "
                                                                                                                     "%"
                                                                                                                     "e"
                                                                                                                     "s"
                                                                                                                     "p"
                                                                                                                     "\n"
                                                                                                                     "j"
                                                                                                                     "n"
                                                                                                                     "z"
                                                                                                                     " "
                                                                                                                     "1"
                                                                                                                     "f"
                                                                                                                     "\n"
                                                                                                                     "j"
                                                                                                                     "m"
                                                                                                                     "p"
                                                                                                                     " "
                                                                                                                     "*" LINK_NAME(
                                                                                                                         "port_replay_jump") "\n"
                                                                                                                                             "1:\n"
                                                                                                                                             "ret\n"
                                                                                                                                             ".globl " LINK_NAME("port_replay_return") "\n" LINK_NAME(
                                                                                                                                                 "port_replay_return") ":\n"
                                                                                                                                                                       "subl $4, %esp\n"
                                                                                                                                                                       "pushal\n"
                                                                                                                                                                       "movl %esp, %ebp\n"
                                                                                                                                                                       "leal 32(%esp), %eax\n"
                                                                                                                                                                       "andl $-16, %esp\n"
                                                                                                                                                                       "subl $12, %esp\n"
                                                                                                                                                                       "pushl %eax\n"
                                                                                                                                                                       "call " LINK_NAME(
                                                                                                                                                                           "port_replay_leave") "\n"
                                                                                                                                                                                                "movl %ebp, %esp\n"
                                                                                                                                                                                                "popal\n"
                                                                                                                                                                                                "ret\n");
/* clang-format on */

/* The trace's events (tools/trace.lua), one a line. */
typedef struct {
    char kind;
    char name[40];
    int has_bytes;
    uint32_t a, b, caller, bytes;
    int line;
    const char* text;
} event_t;
static event_t* events;
static int event_count, next_event;
static char* event_text;

/* The trace disc's link (names.tsv): for each of the port's function rows,
 * the span of its code on that disc, and whether the trace counts its calls
 * (MAIN's libraries and the sound driver are left out). */
typedef struct {
    uint32_t native;
    int row;
} native_t;
static native_t* natives;
static int native_count;
static uint32_t* trace_start;
static uint32_t* trace_end;
enum { CALLER_OUTSIDE, CALLER_GAME, CALLER_LIBRARY, CALLER_DRIVER };
static uint8_t* row_class;
static int vblank_callback_row = -1;
static uint32_t library_start, library_end; /* MAIN's libraries on the trace's disc */

static FILE* ram_file;
static uint32_t* shadow_ram;
static uint32_t* shadow_scratch;
static uint32_t* record;
static uint32_t last_wait;

static int depth;      /* inside a call the replay passes on */
static int delivering; /* in deliver */
static uint32_t random_state;

/* The read CdRead gave: its sectors in scratch until the trace's sectors
 * come. */
static struct {
    uint8_t* game;
    uint8_t* scratch;
    uint32_t count, size, delivered, first;
} cd_read;

/* reads.txt: for each read that spans waits, its buffer and the records that
 * hold it partly read, "ADDRESS BYTES FIRST LAST" (the comparison leaves the
 * buffer out of them). */
static FILE* reads_file;

/* The calls the replay runs, as they return; traced says the game's call
 * has its return in the trace (an A or a C line's r). */
typedef struct {
    int hook, cls, nested, traced;
    uint32_t ret;
    int override;
    uint32_t value;
} call_t;
static call_t calls[256];
static int call_count;

/* Ends the run where the game parts from the trace. */
static void __attribute__((noreturn)) part(const event_t* e, const char* format, ...) {
    va_list args;
    fprintf(stderr, "port: the replay parts from the trace after wait %u", (unsigned)last_wait);
    if (e) {
        fprintf(stderr, ", at line %d (%s)", e->line, e->text);
    }
    fprintf(stderr, ": ");
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fprintf(stderr, "\n");
    if (ram_file) {
        fclose(ram_file);
    }
    if (reads_file) {
        fclose(reads_file);
    }
    exit(6);
}

static void __attribute__((noreturn)) finish(void) {
    fprintf(stderr, "port: the replay follows the trace to its end, %u waits\n", (unsigned)last_wait);
    fclose(ram_file);
    ram_file = NULL;
    fclose(reads_file);
    reads_file = NULL;
    port_run_shot();
    exit(0);
}

/* RAM */

static int changed_runs(const uint32_t* live, uint32_t* shadow, int words, uint32_t base, int n) {
    int i = 0;
    while (i < words) {
        if (live[i] != shadow[i]) {
            int header = n, start = i;
            n += 2;
            while (i < words && live[i] != shadow[i]) {
                record[n++] = live[i];
                shadow[i] = live[i];
                i++;
            }
            record[header] = base + 4 * (uint32_t)start;
            record[header + 1] = (uint32_t)(i - start);
        } else {
            i++;
        }
    }
    return n;
}

static void write_record(uint32_t wait) {
    int n = changed_runs((const uint32_t*)(uintptr_t)RAM_BASE, shadow_ram, RAM_WORDS, RAM_BASE, 3);
    n = changed_runs((const uint32_t*)(uintptr_t)SCRATCH_BASE, shadow_scratch, SCRATCH_WORDS, SCRATCH_BASE, n);
    record[0] = RECORD_MAGIC;
    record[1] = wait;
    record[2] = (uint32_t)(n - 3);
    if (fwrite(record, 4, (size_t)n, ram_file) != (size_t)n) {
        part(NULL, "cannot write ram.bin");
    }
}

/* Callers */

static int compare_natives(const void* a, const void* b) {
    uint32_t x = ((const native_t*)a)->native, y = ((const native_t*)b)->native;
    return x < y ? -1 : x > y;
}

/* The function row whose code holds the return address ra, or -1 outside
 * the game's code. */
static int row_of(uint32_t ra) {
    int low = 0, high = native_count;
    if (ra < (uint32_t)(uintptr_t)port_game_code_start || ra >= (uint32_t)(uintptr_t)port_game_code_end) {
        return -1;
    }
    while (high - low > 1) {
        int middle = (low + high) / 2;
        if (natives[middle].native <= ra) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return native_count && natives[low].native <= ra ? natives[low].row : -1;
}

static int class_of(int row) {
    return row < 0 ? CALLER_OUTSIDE : row_class[row];
}

static const char* row_name(int row) {
    static char name[128];
    if (row < 0) {
        return "code outside the game's";
    }
    snprintf(
        name, sizeof name, "%s.%s", port_loader_modules[port_loader_rows[row].module].id, port_loader_rows[row].name);
    return name;
}

/* names.tsv: module, name, address, code ("-" for data). */
typedef struct {
    int module;
    const char* name;
    uint32_t addr;
    int code;
} name_t;

static int compare_names(const void* a, const void* b) {
    const name_t *x = a, *y = b;
    if (x->module != y->module) {
        return x->module - y->module;
    }
    return strcmp(x->name, y->name);
}

static int compare_name_addrs(const void* a, const void* b) {
    const name_t *x = a, *y = b;
    if (x->module != y->module) {
        return x->module - y->module;
    }
    return x->addr < y->addr ? -1 : x->addr > y->addr;
}

static int module_index(const char* id) {
    int m;
    for (m = 0; m < port_loader_module_count; m++) {
        if (strcmp(port_loader_modules[m].id, id) == 0) {
            return m;
        }
    }
    return -1;
}

static char* read_file(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    char* data;
    long length;
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    length = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc((size_t)length + 1);
    if (!data || fread(data, 1, (size_t)length, f) != (size_t)length) {
        fclose(f);
        free(data);
        return NULL;
    }
    fclose(f);
    data[length] = 0;
    *size = (size_t)length;
    return data;
}

static const name_t* find_name(const name_t* sorted, int count, int module, const char* name) {
    name_t key;
    key.module = module;
    key.name = name;
    return bsearch(&key, sorted, (size_t)count, sizeof key, compare_names);
}

static int load_names(const char* path) {
    size_t size;
    char* text = read_file(path, &size);
    char* line;
    name_t *names, *by_addr;
    int count = 0, capacity = 16384, row, main_module = port_loader_main, code_count = 0;
    const name_t *spu_init, *card_end, *driver_start;
    if (!text) {
        fprintf(stderr, "port: --replay: cannot read %s\n", path);
        return -1;
    }
    names = malloc(sizeof *names * (size_t)capacity);
    for (line = text; *line;) {
        char* end = strchr(line, '\n');
        char* fields[4];
        int f;
        if (end) {
            *end = 0;
        }
        if (line[0] != '#' && line[0]) {
            fields[0] = line;
            for (f = 1; f < 4; f++) {
                fields[f] = strchr(fields[f - 1], '\t');
                if (!fields[f]) {
                    break;
                }
                *fields[f]++ = 0;
            }
            if (f == 4) {
                int module = module_index(fields[0]);
                if (module >= 0) {
                    if (count == capacity) {
                        capacity *= 2;
                        names = realloc(names, sizeof *names * (size_t)capacity);
                    }
                    names[count].module = module;
                    names[count].name = fields[1];
                    names[count].addr = (uint32_t)strtoul(fields[2], NULL, 16);
                    names[count].code = strcmp(fields[3], "-") != 0;
                    count++;
                }
            }
        }
        if (!end) {
            break;
        }
        line = end + 1;
    }
    by_addr = malloc(sizeof *by_addr * (size_t)count);
    for (row = 0; row < count; row++) {
        if (names[row].code) {
            by_addr[code_count++] = names[row];
        }
    }
    qsort(names, (size_t)count, sizeof *names, compare_names);
    qsort(by_addr, (size_t)code_count, sizeof *by_addr, compare_name_addrs);
    spu_init = find_name(names, count, main_module, "SpuInit");
    card_end = find_name(names, count, main_module, "g_psyq_card_restore_template");
    driver_start = find_name(names, count, main_module, "suzuki_smd_create_music");
    if (!spu_init || !card_end || !driver_start) {
        fprintf(stderr, "port: --replay: %s does not place MAIN's libraries\n", path);
        return -1;
    }
    library_start = spu_init->addr;
    library_end = card_end->addr;
    trace_start = calloc((size_t)port_loader_row_count, sizeof *trace_start);
    trace_end = calloc((size_t)port_loader_row_count, sizeof *trace_end);
    row_class = calloc((size_t)port_loader_row_count, 1);
    for (row = 0; row < port_loader_row_count; row++) {
        const port_loader_row_t* r = &port_loader_rows[row];
        const name_t* found = find_name(names, count, r->module, r->name);
        row_class[row] = CALLER_GAME;
        if (!found) {
            continue;
        }
        trace_start[row] = found->addr;
        {
            /* The next function of its module on the trace's disc. */
            int low = 0, high = code_count;
            while (low < high) {
                int middle = (low + high) / 2;
                if (by_addr[middle].module < r->module
                    || (by_addr[middle].module == r->module && by_addr[middle].addr <= found->addr)) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }
            trace_end[row]
                = low < code_count && by_addr[low].module == r->module ? by_addr[low].addr : found->addr + r->size;
        }
        if (r->module == main_module) {
            if (found->addr >= spu_init->addr && found->addr < card_end->addr) {
                row_class[row] = CALLER_LIBRARY;
            } else if (found->addr >= driver_start->addr && found->addr < spu_init->addr) {
                row_class[row] = CALLER_DRIVER;
            }
            if (strcmp(r->name, "main_system_handle_vsync_callback") == 0) {
                vblank_callback_row = row;
            }
        }
    }
    free(by_addr);
    /* names keeps the strings of text the rows no longer need. */
    free(names);
    free(text);
    return 0;
}

/* Events */

static int parse_events(const char* path) {
    size_t size;
    char* line;
    int capacity = 65536, number = 0;
    event_text = read_file(path, &size);
    if (!event_text) {
        fprintf(stderr, "port: --replay: cannot read %s\n", path);
        return -1;
    }
    events = malloc(sizeof *events * (size_t)capacity);
    for (line = event_text; *line;) {
        char* end = strchr(line, '\n');
        event_t e;
        int ok = 1;
        unsigned int a = 0, b = 0, caller = 0, bytes = 0;
        int n = 0;
        /* sscanf measures its whole string first: a line at a time. */
        if (end) {
            *end = 0;
        }
        number++;
        memset(&e, 0, sizeof e);
        e.kind = line[0];
        e.line = number;
        e.text = line;
        switch (e.kind) {
        case '#':
            ok = strncmp(line, "# fft-trace 2 ", 14) == 0;
            break;
        case 'W': /* N MODE CALLER VCOUNT CYCLES */
            ok = sscanf(line, "W %u %d %x", &a, (int*)&b, &caller) == 3;
            break;
        case 'w':
        case 'G':
        case 'r':
            ok = sscanf(line + 2, "%d", (int*)&a) == 1;
            break;
        case 'O':
        case 'N':
            ok = sscanf(line + 2, "%d %x", (int*)&a, &caller) == 2;
            break;
        case 'R':
            ok = sscanf(line, "R %x", &caller) == 1;
            break;
        case 'Z':
            ok = sscanf(line, "Z %x %x", &a, &caller) == 2;
            break;
        case 'P':
            ok = sscanf(line, "P %x", &a) == 1;
            break;
        case 'A':
            ok = sscanf(line, "A %39s %x", e.name, &caller) == 2;
            break;
        case 'C':
            n = sscanf(line, "C %39s %x %x %x %x", e.name, &a, &b, &caller, &bytes);
            ok = n >= 4;
            e.has_bytes = n == 5;
            break;
        case 'y':
            ok = sscanf(line, "y %39s %d %x", e.name, (int*)&a, &caller) == 3;
            break;
        case 'c':
            ok = sscanf(line, "c %u", &a) == 1;
            break;
        case 'T':
            ok = sscanf(line, "T %x", &caller) == 1;
            break;
        case 'B':
        case 'S':
        case 'Q':
        case 'K':
        case 'E':
            break;
        default:
            ok = 0;
        }
        if (!ok) {
            fprintf(stderr, "port: --replay: %s:%d is no line of a trace\n", path, number);
            return -1;
        }
        e.a = a;
        e.b = b;
        e.caller = caller;
        e.bytes = bytes;
        if (e.kind != '#') {
            if (event_count == capacity) {
                capacity *= 2;
                events = realloc(events, sizeof *events * (size_t)capacity);
            }
            events[event_count++] = e;
        }
        if (!end) {
            break;
        }
        line = end + 1;
    }
    if (!event_count || events[event_count - 1].kind != 'E') {
        fprintf(stderr, "port: --replay: %s has no end line\n", path);
        return -1;
    }
    return 0;
}

/* Whether a T line's StCdInterrupt comes from the CD's interrupt (in the
 * library), not from the movie's MDEC callback. */
static int from_drive(const event_t* e) {
    return e->caller >= library_start && e->caller < library_end;
}

/* Whether the stream puts off the sector of the T line at index: the MDEC
 * callback of the next K takes it, before the drive gives another. */
static int put_off(int index) {
    int i;
    for (i = index + 1; i + 1 < event_count; i++) {
        if (events[i].kind == 'K') {
            return events[i + 1].kind == 'T' && !from_drive(&events[i + 1]);
        }
        if (events[i].kind == 'T' || events[i].kind == 'E') {
            return 0;
        }
    }
    return 0;
}

/* The trace's next event, which must be of kind (and name) and come from
 * the caller row (a P line names no caller); what says what the game calls.
 * The trace's end ends the run. */
static const event_t* expect(char kind, const char* name, int row, const char* what) {
    const event_t* e = &events[next_event];
    if (e->kind == 'E') {
        finish();
    }
    if (e->kind != kind || (name && strcmp(e->name, name) != 0)) {
        part(e, "the game calls %s from %s", what, row_name(row));
    }
    if (kind != 'P' && !(e->caller >= trace_start[row] && e->caller < trace_end[row])) {
        part(e, "the game calls %s from %s, at 0x%08x on the trace's disc", what, row_name(row),
            (unsigned)trace_start[row]);
    }
    next_event++;
    return e;
}

/* The next sector of the read CdRead gave. */
/* The read ends, or a new read leaves it: the records since it began hold
 * its buffer partly read. */
static void end_read(void) {
    if (cd_read.scratch && cd_read.first <= last_wait) {
        fprintf(reads_file, "%08x %u %u %u\n", (unsigned)(uintptr_t)cd_read.game,
            (unsigned)(cd_read.count * cd_read.size), (unsigned)cd_read.first, (unsigned)last_wait);
    }
}

static void deliver_sector(const event_t* e) {
    if (!cd_read.scratch || cd_read.delivered == cd_read.count) {
        part(e, "no read of the port's CdRead waits for a sector");
    }
    memcpy(cd_read.game + cd_read.delivered * cd_read.size, cd_read.scratch + cd_read.delivered * cd_read.size,
        cd_read.size);
    cd_read.delivered++;
    if (cd_read.delivered == cd_read.count) {
        end_read();
    }
}

/* The interrupts the trace has before its next call of the game's, in its
 * order. A sector of the stream comes from the drive's next data sector,
 * whose interrupt runs StCdInterrupt (its hook takes the trace's line); the
 * MDEC output's callback may run it too, as the line after its own. */
static void deliver(void) {
    if (delivering || depth) {
        return;
    }
    delivering = 1;
    for (;;) {
        const event_t* e = &events[next_event];
        int before = next_event, tries;
        switch (e->kind) {
        case 'B':
            next_event++;
            Psyz_ClockFireVBlank();
            continue;
        case 'S':
            next_event++;
            if (!Psyz_ClockFireCounter(2)) {
                part(e, "the port's root counter 2 raises no interrupt");
            }
            continue;
        case 'c':
            next_event++;
            deliver_sector(e);
            continue;
        case 'K':
            next_event++;
            if (!Psyz_ClockFireMdecOut()) {
                part(e, "the port's MDEC output has no transfer to end");
            }
            continue;
        case 'T':
            /* The console's MDEC channel can show its transfer done before
             * the transfer's interrupt; the stream saw it busy when it put
             * the sector off. */
            if (!Psyz_ClockShowMdecOutBusy(put_off(next_event)) && put_off(next_event)) {
                part(e, "the trace's stream puts a sector off while the port's MDEC output has no transfer");
            }
            for (tries = 0; tries < 64 && next_event == before; tries++) {
                if (!Psyz_ClockFireDrive()) {
                    part(e, "the port's drive does not read");
                }
            }
            if (next_event == before) {
                part(e, "the port's drive gives the stream no sector in 64");
            }
            continue;
        case 'Q':
            part(e, "the SPU's interrupt, which the replay does not give");
        default:
            break;
        }
        break;
    }
    delivering = 0;
}

void port_replay_spin(void) {
    deliver();
}

/* Hooks */

static void hook_set(int i) {
    uint8_t jump[5];
    int32_t offset = (int32_t)((intptr_t)(port_replay_stubs + 8 * i) - (intptr_t)(hooks[i].at + 5));
    jump[0] = 0xe9;
    memcpy(jump + 1, &offset, 4);
    if (!port_memory_write_code(hooks[i].at, jump, 5)) {
        part(NULL, "the system refuses a write over %s", hooks[i].name);
    }
}

static void hook_clear(int i) {
    if (!port_memory_write_code(hooks[i].at, hooks[i].saved, 5)) {
        part(NULL, "the system refuses a write over %s", hooks[i].name);
    }
}

/* Runs the hooked function: its return comes to port_replay_leave, which
 * hooks it again. */
static int run(int hook, uint32_t* slot, int cls) {
    call_t* call;
    if (call_count == (int)(sizeof calls / sizeof calls[0])) {
        part(NULL, "the hooked calls nest too deep");
    }
    call = &calls[call_count++];
    call->hook = hook;
    call->cls = cls;
    call->ret = slot[1];
    call->nested = 0;
    call->traced = 0;
    call->override = 0;
    slot[1] = (uint32_t)(uintptr_t)port_replay_return;
    hook_clear(hook);
    port_replay_jump = (uint32_t)(uintptr_t)hooks[hook].at;
    return 0;
}

/* Runs the hooked function with no interrupt given inside it: the trace
 * places one that came there after the call. */
static int nested(int hook, uint32_t* slot, int cls) {
    run(hook, slot, cls);
    calls[call_count - 1].nested = 1;
    depth++;
    return 0;
}

/* Runs the game's call of an A or a C line, whose return the trace has. */
static int traced(int hook, uint32_t* slot, int cls, int nest) {
    if (nest) {
        nested(hook, slot, cls);
    } else {
        run(hook, slot, cls);
    }
    calls[call_count - 1].traced = 1;
    return 0;
}

/* Returns value at once, without the function. */
static int answer(uint32_t* slot, uint32_t value) {
    slot[-1] = value;
    return 1;
}

static uint32_t next_random(void) {
    random_state = random_state * 0x41c64e6du + 0x3039u;
    return (random_state >> 16) & 0x7fff;
}

/* A RAM address the game passes, as the port's pointer, or NULL. */
static uint8_t* ram_pointer(uint32_t address) {
    return address >= RAM_BASE && address < RAM_BASE + 4 * RAM_WORDS ? (uint8_t*)(uintptr_t)address : NULL;
}

/* An address of the game's RAM or of its stacks (threads.c keeps them in the
 * 16 MiB from the RAM's start), or NULL. */
static const uint8_t* game_pointer(uint32_t address) {
    return address >= RAM_BASE && address < RAM_BASE + 0x1000000 ? (const uint8_t*)(uintptr_t)address : NULL;
}

int port_replay_enter(uint32_t* slot) {
    int hook = (int)((slot[0] - (uint32_t)(uintptr_t)port_replay_stubs - 5) / 8);
    uint32_t* args = slot + 2;
    int row = row_of(slot[1]);
    int cls = class_of(row);
    const event_t* e;
    char what[64];
    if (hook < 0 || hook >= HOOKS) {
        part(NULL, "a call reaches no hook");
    }
    if (hook >= HOOK_DRIVER) {
        if (cls != CALLER_GAME || depth) {
            return run(hook, slot, CALLER_OUTSIDE);
        }
        deliver();
        expect('A', hooks[hook].name, row, hooks[hook].name);
        return traced(hook, slot, cls, 1);
    }
    switch (hook) {
    case HOOK_VSYNC: {
        int mode = (int)args[0];
        if (cls != CALLER_GAME) {
            return answer(slot, mode < 0 ? Psyz_ClockFrames() : 0);
        }
        deliver();
        snprintf(what, sizeof what, "VSync(%d)", mode);
        if (mode < 0) {
            return answer(slot, expect('N', NULL, row, what)->a);
        }
        if (mode == 1) {
            return answer(slot, expect('O', NULL, row, what)->a);
        }
        e = expect('W', NULL, row, what);
        if ((int)e->b != mode) {
            next_event--;
            part(e, "the game calls %s", what);
        }
        last_wait = e->a;
        write_record(e->a);
        deliver();
        e = &events[next_event];
        if (e->kind == 'E') {
            finish();
        }
        if (e->kind != 'w') {
            part(e, "the port's wait %u ends before it", (unsigned)last_wait);
        }
        next_event++;
        return answer(slot, e->a);
    }
    case HOOK_PAD_READ:
        if (cls != CALLER_GAME) {
            return run(hook, slot, cls);
        }
        deliver();
        return answer(slot, expect('P', NULL, row, "PadRead")->a);
    case HOOK_RAND:
        if (row >= 0 && row == vblank_callback_row) {
            return answer(slot, next_random());
        }
        if (cls == CALLER_GAME) {
            deliver();
            expect('R', NULL, row, "rand");
        }
        return answer(slot, next_random());
    case HOOK_SRAND:
        if (cls == CALLER_GAME) {
            deliver();
            e = expect('Z', NULL, row, "srand");
            if (e->a != args[0]) {
                part(e, "the game seeds rand with 0x%08x", (unsigned)args[0]);
            }
        }
        random_state = args[0];
        return answer(slot, 0);
    case HOOK_CD_SYNC:
    case HOOK_CD_READY:
    case HOOK_CD_READ_SYNC:
        if (cls != CALLER_GAME) {
            return run(hook, slot, cls);
        }
        deliver();
        e = expect('y', hooks[hook].name, row, hooks[hook].name);
        /* A read the game polls (CdReady, then CdGetSector: WLDCORE's
         * stream) has its sector where the console's poll found one: the
         * trace marks a sector only where CdRead's callback or the stream
         * takes it. */
        if (hook == HOOK_CD_READY && e->a == CD_DATA_READY && !Psyz_ClockFireDrive()) {
            part(e, "the port's drive does not read");
        }
        run(hook, slot, cls);
        calls[call_count - 1].override = 1;
        calls[call_count - 1].value = e->a;
        return 0;
    case HOOK_CD_READ:
        if (cls != CALLER_GAME) {
            return run(hook, slot, cls);
        }
        deliver();
        e = expect('C', "CdRead", row, "CdRead");
        if (e->a != args[0]) {
            part(e, "the game reads %u sectors", (unsigned)args[0]);
        }
        if (cd_read.delivered < cd_read.count) {
            end_read();
        }
        free(cd_read.scratch);
        cd_read.count = args[0];
        cd_read.first = last_wait + 1;
        cd_read.size = (args[2] & 0x30) == 0 ? 2048 : (args[2] & 0x30) == 0x20 ? 2340 : 2328;
        cd_read.scratch = calloc(cd_read.count, cd_read.size);
        cd_read.game = ram_pointer(args[1]);
        cd_read.delivered = 0;
        if (!cd_read.scratch || !cd_read.game) {
            part(e, "the game reads into 0x%08x", (unsigned)args[1]);
        }
        args[1] = (uint32_t)(uintptr_t)cd_read.scratch;
        return traced(hook, slot, cls, 0);
    case HOOK_CD_CONTROL:
    case HOOK_CD_CONTROL_F:
    case HOOK_CD_CONTROL_B:
    case HOOK_CD_READ2:
        if (cls != CALLER_GAME) {
            return run(hook, slot, cls);
        }
        deliver();
        e = expect('C', hooks[hook].name, row, hooks[hook].name);
        if (e->a != (hook == HOOK_CD_READ2 ? args[0] : args[0] & 0xff)) {
            part(e, "the game calls %s(0x%x)", hooks[hook].name, (unsigned)args[0]);
        }
        if (e->has_bytes && hook != HOOK_CD_READ2) {
            /* The bytes the command reads: CdlSetloc's 3, CdlSetfilter's 2,
             * CdlSetmode's and CdlPlay's 1; the trace has 3 whatever they
             * are. */
            int used = e->a == 0x02 ? 3 : e->a == 0x0d ? 2 : e->a == 0x0e || e->a == 0x03 ? 1 : 0;
            const uint8_t* p = game_pointer(args[1]);
            uint32_t bytes = p ? (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2] : 0;
            uint32_t mask = used == 3 ? 0xffffffu : used == 2 ? 0xffff00u : used ? 0xff0000u : 0;
            if ((bytes & mask) != (e->bytes & mask)) {
                part(e, "the game passes %s the bytes %06x", hooks[hook].name, (unsigned)bytes);
            }
        }
        return traced(hook, slot, cls, 0);
    case HOOK_ST_GET_NEXT:
        if (cls != CALLER_GAME) {
            return run(hook, slot, cls);
        }
        deliver();
        return nested(hook, slot, cls);
    case HOOK_ST_UNSET_RING:
        /* It takes the drive's callbacks from the stream: the sectors before
         * it run StCdInterrupt. */
        if (cls != CALLER_GAME) {
            return run(hook, slot, cls);
        }
        deliver();
        expect('C', "StUnSetRing", row, "StUnSetRing");
        return traced(hook, slot, cls, 0);
    case HOOK_ST_CD_INTERRUPT:
        e = &events[next_event];
        if (e->kind != 'T'
            || (cls == CALLER_GAME ? !(e->caller >= trace_start[row] && e->caller < trace_end[row]) : !from_drive(e))) {
            part(e, "StCdInterrupt runs, from %s", row_name(row));
        }
        next_event++;
        return nested(hook, slot, cls);
    }
    return run(hook, slot, cls);
}

void port_replay_leave(uint32_t* slot) {
    call_t call;
    if (!call_count) {
        part(NULL, "a hooked call returns that the replay did not run");
    }
    call = calls[--call_count];
    hook_set(call.hook);
    slot[0] = call.ret;
    if (call.override) {
        slot[-1] = call.value;
    }
    if (call.nested) {
        depth--;
    }
    if (call.traced) {
        /* The interrupts that came during the call, then its return: a CD
         * command returns what it returned on the trace (the drive's
         * answer), a driver entry must return the same, save a pointer
         * into the driver's memory, which the RAM's comparison follows. */
        const event_t* e;
        const char* name = hooks[call.hook].name;
        deliver();
        e = &events[next_event];
        if (e->kind == 'E') {
            finish();
        }
        if (e->kind != 'r') {
            part(e, "%s returns", name);
        }
        if (call.hook < HOOK_DRIVER) {
            slot[-1] = e->a;
        } else if ((strcmp(name, "suzuki_smd_is_music_playing") == 0 || strcmp(name, "suzuki_sound_get_type") == 0)
            && slot[-1] != e->a) {
            part(e, "%s returns %d", name, (int)slot[-1]);
        }
        next_event++;
    }
    if (call.hook == HOOK_ST_GET_NEXT && call.cls == CALLER_GAME) {
        const event_t* e;
        deliver();
        e = &events[next_event];
        if (e->kind == 'E') {
            finish();
        }
        if (e->kind != 'G' || (int)e->a != (int)slot[-1]) {
            part(e, "StGetNext returns %d", (int)slot[-1]);
        }
        next_event++;
    }
}

static int add_hook(int i, const char* name, void* at) {
    if (!at) {
        fprintf(stderr, "port: --replay: the port has no %s\n", name);
        return -1;
    }
    hooks[i].name = name;
    hooks[i].at = at;
    memcpy(hooks[i].saved, at, 5);
    return 0;
}

/* The code of MAIN's row name. */
static void* main_row(const char* name) {
    const port_loader_module_t* m = &port_loader_modules[port_loader_main];
    int row;
    for (row = m->first_row; row < m->first_row + m->rows; row++) {
        if (strcmp(port_loader_rows[row].name, name) == 0) {
            return (void*)(uintptr_t)port_loader_native(row);
        }
    }
    return NULL;
}

static void add_native(uint32_t native, int row) {
    if (native) {
        natives[native_count].native = native;
        natives[native_count].row = row;
        native_count++;
    }
}

int port_replay_start(const char* dir) {
    char path[1024];
    int row, i, failed = 0;
    snprintf(path, sizeof path, "%s/names.tsv", dir);
    if (load_names(path) != 0) {
        return -1;
    }
    snprintf(path, sizeof path, "%s/events.txt", dir);
    if (parse_events(path) != 0) {
        return -1;
    }
    natives = malloc(sizeof *natives * (size_t)(port_loader_row_count + 2 * port_changed_function_count));
    for (row = 0; row < port_loader_row_count; row++) {
        add_native(port_loader_native(row), row);
    }
    /* A changed function's code is its versions': the row's own is a jump. */
    for (i = 0; i < port_changed_function_count; i++) {
        add_native((uint32_t)(uintptr_t)port_changed_functions[i].changed, port_changed_functions[i].row);
        add_native((uint32_t)(uintptr_t)port_changed_functions[i].original, port_changed_functions[i].row);
    }
    qsort(natives, (size_t)native_count, sizeof *natives, compare_natives);
    failed |= add_hook(HOOK_VSYNC, "VSync", replay_psyz_VSync);
    failed |= add_hook(HOOK_PAD_READ, "PadRead", replay_psyz_PadRead);
    failed |= add_hook(HOOK_RAND, "rand", replay_psyz_rand);
    failed |= add_hook(HOOK_SRAND, "srand", replay_psyz_srand);
    failed |= add_hook(HOOK_CD_SYNC, "CdSync", replay_psyz_CdSync);
    failed |= add_hook(HOOK_CD_READY, "CdReady", replay_psyz_CdReady);
    failed |= add_hook(HOOK_CD_READ_SYNC, "CdReadSync", replay_psyz_CdReadSync);
    failed |= add_hook(HOOK_CD_READ, "CdRead", replay_psyz_CdRead);
    failed |= add_hook(HOOK_CD_CONTROL, "CdControl", replay_psyz_CdControl);
    failed |= add_hook(HOOK_CD_CONTROL_F, "CdControlF", replay_psyz_CdControlF);
    failed |= add_hook(HOOK_CD_CONTROL_B, "CdControlB", replay_psyz_CdControlB);
    failed |= add_hook(HOOK_CD_READ2, "CdRead2", main_row("CdRead2"));
    failed |= add_hook(HOOK_ST_GET_NEXT, "StGetNext", main_row("StGetNext"));
    failed |= add_hook(HOOK_ST_CD_INTERRUPT, "StCdInterrupt", main_row("StCdInterrupt"));
    failed |= add_hook(HOOK_ST_UNSET_RING, "StUnSetRing", main_row("StUnSetRing"));
    for (i = 0; i < DRIVER_ENTRIES; i++) {
        failed |= add_hook(HOOK_DRIVER + i, driver_entries[i], main_row(driver_entries[i]));
    }
    if (failed) {
        return -1;
    }
    snprintf(path, sizeof path, "%s/ram.bin", dir);
    ram_file = fopen(path, "wb");
    shadow_ram = calloc(RAM_WORDS, 4);
    shadow_scratch = calloc(SCRATCH_WORDS, 4);
    record = malloc(4 * (3 + 2 * (size_t)(RAM_WORDS + SCRATCH_WORDS)));
    if (!ram_file || !shadow_ram || !shadow_scratch || !record) {
        fprintf(stderr, "port: --replay: cannot write %s\n", path);
        return -1;
    }
    snprintf(path, sizeof path, "%s/reads.txt", dir);
    reads_file = fopen(path, "w");
    if (!reads_file) {
        fprintf(stderr, "port: --replay: cannot write %s\n", path);
        return -1;
    }
    for (i = 0; i < HOOKS; i++) {
        hook_set(i);
    }
    fprintf(stderr, "port: the replay follows %d events of %s\n", event_count, dir);
    return 0;
}
