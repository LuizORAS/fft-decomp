/* A run's script (run.h): where the program stops, how many frames the game
 * may show, the buttons tapped on the first pad and the picture it writes
 * where it ends, each frame counted at the game's VSync, on its thread. */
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

static char stop_name[96];
static unsigned int frame_limit;
static unsigned int first_frame;
static unsigned int taps[16];
static int tap_count;
static const char* shot_file;

/* Where the game calls the function --stop-at names: its first bytes jump
 * here. */
static void reached(void) {
    char line[160];
    snprintf(line, sizeof line, "the game reaches %s at frame %u, where --stop-at stops it", stop_name,
        Psyz_ClockFrames() - first_frame);
    port_trap(line);
}

int port_run_stop_at(const char* name) {
    const char* dot = strchr(name, '.');
    int row, found = 0;
    snprintf(stop_name, sizeof stop_name, "%s", name);
    for (row = 0; row < port_loader_row_count; row++) {
        const port_loader_row_t* r = &port_loader_rows[row];
        const char* module = port_loader_modules[r->module].id;
        uint8_t jump[5];
        int32_t to;
        uint8_t* at;
        if (dot ? strncmp(name, module, (size_t)(dot - name)) != 0 || module[dot - name] != 0
                    || strcmp(dot + 1, r->name) != 0
                : strcmp(name, r->name) != 0) {
            continue;
        }
        at = (uint8_t*)(uintptr_t)port_loader_native(row);
        if (!at) {
            fprintf(stderr, "port: --stop-at: the port has no body for %s.%s yet\n", module, r->name);
            continue;
        }
        /* jmp rel32 over the function's first bytes, which it never runs
         * then: the compiler aligns each function to 16 bytes, so a shorter
         * one is followed by padding. */
        to = (int32_t)((intptr_t)reached - (intptr_t)(at + sizeof jump));
        jump[0] = 0xe9;
        memcpy(jump + 1, &to, sizeof to);
        if (!port_memory_write_code(at, jump, sizeof jump)) {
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

void port_run_shot(void) {
    SDL_Surface* surface;
    unsigned char* rgb;
    int width, height;
    if (!shot_file) {
        return;
    }
    rgb = Psyz_VideoAllocCapturedFrame(&width, &height);
    if (!rgb) {
        fprintf(stderr, "port: --shot: PSY-Z gives no picture\n");
        return;
    }
    surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGB24, rgb, width * 3);
    if (!surface || !SDL_SavePNG(surface, shot_file)) {
        fprintf(stderr, "port: --shot: %s: %s\n", shot_file, SDL_GetError());
    }
    SDL_DestroySurface(surface);
    free(rgb);
}

int port_run_tap(const char* buttons) {
    static const struct {
        const char* name;
        unsigned int mask;
    } names[] = {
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
    const char* p = buttons;
    while (*p) {
        size_t length = strcspn(p, ",");
        int i;
        for (i = 0; i < (int)(sizeof names / sizeof names[0]); i++) {
            if (strlen(names[i].name) == length && strncmp(p, names[i].name, length) == 0) {
                break;
            }
        }
        if (i == (int)(sizeof names / sizeof names[0]) || tap_count == (int)(sizeof taps / sizeof taps[0])) {
            fprintf(stderr, "port: --tap: %.*s is not a button of the pad, or one too many\n", (int)length, p);
            return -1;
        }
        taps[tap_count++] = names[i].mask;
        p += length;
        if (*p == ',') {
            p++;
        }
    }
    return 0;
}

/* Each VSync of the game, before the pad is read: the frame's taps, or the
 * end of the run. */
static void on_vsync(void) {
    unsigned int frame = Psyz_ClockFrames() - first_frame;
    if (frame_limit && frame >= frame_limit) {
        if (stop_name[0]) {
            fprintf(stderr, "port: the game shows %u frames without reaching %s, the run's limit (--frames)\n", frame,
                stop_name);
        } else {
            fprintf(stderr, "port: the game shows %u frames, the run's limit (--frames)\n", frame);
        }
        port_run_shot();
        exit(5);
    }
    if (tap_count) {
        unsigned int pressed = frame % TAP_PERIOD < TAP_HOLD ? taps[frame / TAP_PERIOD % tap_count] : 0;
        char pad[4];
        pad[0] = 0x00;
        pad[1] = (char)PSYZ_CTRL_DIGITAL_PAD;
        pad[2] = (char)~(pressed >> 8);
        pad[3] = (char)~pressed;
        Psyz_PadsSet(0, pad, sizeof pad);
    }
}

void port_run_start(void) {
    first_frame = Psyz_ClockFrames();
    Psyz_SetVSyncCb(on_vsync);
}
