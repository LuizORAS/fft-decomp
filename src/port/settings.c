/* The program's settings (settings.h). */
#include "settings.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "changes.h"
#include "loader_table.h"

#define SETTINGS_FILE "settings.txt"
#define NAME_ROOM     64

/* What each port_switch_when_e says to the player. */
static const char* const when_text[] = {
    [PORT_SWITCH_NOW] = "at once",
    [PORT_SWITCH_BATTLE] = "by the next battle",
    [PORT_SWITCH_SCREEN] = "the next time its screen opens",
    [PORT_SWITCH_LOAD] = "the next time the game reads its file",
    [PORT_SWITCH_RESTART] = "the next time the program starts",
};

/* The length of the text at `start` up to `end` without the blanks around it, `start` moved past
 * those before it. */
static size_t trim(const char** start, const char* end) {
    while (*start < end && SDL_isspace((unsigned char)**start)) {
        (*start)++;
    }
    while (end > *start && SDL_isspace((unsigned char)end[-1])) {
        end--;
    }
    return (size_t)(end - *start);
}

/* Reads a setting, NAME = VALUE up to `end`, into name and *on; returns what is wrong with it, or
 * NULL. */
static const char* parse(const char* text, const char* end, char name[NAME_ROOM], int* on) {
    const char* equals = memchr(text, '=', (size_t)(end - text));
    const char* value = equals ? equals + 1 : end;
    size_t name_length = trim(&text, equals ? equals : end);
    size_t value_length = trim(&value, end);

    snprintf(name, NAME_ROOM, "%.*s", (int)name_length, text);
    if (equals && value_length == 2 && SDL_strncasecmp(value, "on", 2) == 0) {
        *on = 1;
    } else if (equals && value_length == 3 && SDL_strncasecmp(value, "off", 3) == 0) {
        *on = 0;
    } else {
        return "is not NAME = on or NAME = off";
    }
    return name_length < NAME_ROOM && port_changes_known(name)
        ? NULL
        : "names no switch, no group and not all (--list-settings lists them)";
}

/* Takes the lines of a file's text; `file` is its name, for the reports. */
static void take_lines(const char* file, const char* text) {
    int line;

    for (line = 1; *text; line++) {
        const char* next = text + strcspn(text, "\n");
        const char* end = text + strcspn(text, "#\n");
        const char* start = text;
        size_t length = trim(&start, end);
        char name[NAME_ROOM];
        int on;

        if (length > 0) {
            const char* wrong = parse(start, start + length, name, &on);
            if (wrong) {
                fprintf(stderr, "port: %s, line %d: \"%.*s\" %s; left out\n", file, line, (int)length, start, wrong);
            } else {
                port_changes_set(name, on);
            }
        }
        text = *next ? next + 1 : next;
    }
}

int port_settings_read(const char* file) {
    char* beside = NULL;
    char* text;
    size_t size;
    int result = -1;

    if (!file) {
        const char* base = SDL_GetBasePath();
        if (!base || SDL_asprintf(&beside, "%s" SETTINGS_FILE, base) < 0 || !SDL_GetPathInfo(beside, NULL)) {
            SDL_free(beside);
            return 0;
        }
    }
    text = SDL_LoadFile(file ? file : beside, &size);
    if (text && size >= 2 && (memcmp(text, "\xff\xfe", 2) == 0 || memcmp(text, "\xfe\xff", 2) == 0)) {
        /* UTF-16, as Windows' PowerShell writes what a program prints to a file. */
        char* utf8 = SDL_iconv_string("UTF-8", text[0] == '\xff' ? "UTF-16LE" : "UTF-16BE", text + 2, size - 2);
        SDL_free(text);
        text = utf8;
    }
    if (text) {
        take_lines(
            file ? file : beside, memcmp(text, "\xef\xbb\xbf", SDL_min(size, 3)) == 0 && size >= 3 ? text + 3 : text);
        result = 0;
    } else {
        fprintf(stderr, "port: the settings file %s cannot be read: %s\n", file ? file : beside, SDL_GetError());
    }
    SDL_free(text);
    SDL_free(beside);
    return result;
}

int port_settings_check(const char* text) {
    char name[NAME_ROOM];
    int on;
    const char* wrong = parse(text, text + strlen(text), name, &on);

    if (wrong) {
        fprintf(stderr, "port: the setting \"%s\" %s\n", text, wrong);
    }
    return wrong == NULL;
}

/* The functions a setting turned are those whose jump goes elsewhere than before it, so what it
 * prints is what the game runs from then on. */
int port_settings_set(const char* text) {
    void (**before)(void);
    int* on_before;
    char name[NAME_ROOM];
    int on, index, functions = 0, edits = 0, one_switch = 0;

    if (!port_settings_check(text)) {
        return -1;
    }
    parse(text, text + strlen(text), name, &on);
    before = malloc((size_t)(port_changed_function_count + 1) * sizeof(*before));
    on_before = malloc((size_t)(port_switch_count + 1) * sizeof(*on_before));
    if (!before || !on_before) {
        free(before);
        free(on_before);
        fprintf(stderr, "port: out of memory\n");
        return -1;
    }
    memcpy(before, port_changed_targets, (size_t)port_changed_function_count * sizeof(*before));
    memcpy(on_before, port_switch_on, (size_t)port_switch_count * sizeof(*on_before));
    port_changes_set(name, on);
    for (index = 0; index < port_changed_function_count; index++) {
        functions += before[index] != port_changed_targets[index];
    }
    for (index = 0; index < port_loader_edit_count; index++) {
        int s = port_loader_edits[index].switch_index;
        edits += on_before[s] != port_switch_on[s];
    }
    for (index = 0; index < port_switch_count; index++) {
        one_switch |= strcmp(port_switches[index].name, name) == 0;
    }
    fprintf(stderr, "port: %s is %s: %d functions and %d data edits change%s", name, on ? "on" : "off", functions,
        edits, one_switch && functions ? ":" : "");
    for (index = 0; one_switch && index < port_changed_function_count; index++) {
        if (before[index] != port_changed_targets[index]) {
            fprintf(stderr, " %s", port_loader_rows[port_changed_functions[index].row].name);
        }
    }
    fputc('\n', stderr);
    free(before);
    free(on_before);
    return 0;
}

void port_settings_report(void) {
    int index, on = 0, rarer;

    for (index = 0; index < port_switch_count; index++) {
        on += port_switch_on[index];
    }
    fprintf(
        stderr, "port: settings: %d of the %d switches of the Developer's Cut's changes are on", on, port_switch_count);
    rarer = on * 2 < port_switch_count;
    if (on != 0 && on != port_switch_count) {
        fprintf(stderr, "; %s:", rarer ? "on" : "off");
        for (index = 0; index < port_switch_count; index++) {
            if (port_switch_on[index] == rarer) {
                fprintf(stderr, " %s", port_switches[index].name);
            }
        }
    }
    fputc('\n', stderr);
}

void port_settings_list(void) {
    int index, group = -1;

    printf("# The settings of the port: which changes of the Developer's Cut are on. Off, the\n"
           "# game does what the original does. Saved as " SETTINGS_FILE " beside the program, this\n"
           "# list is its settings file. A line can also name a group, or all; the last\n"
           "# line to name a switch decides, and what no line names is on.\n");
    for (index = 0; index < port_switch_count; index++) {
        const port_switch_t* s = &port_switches[index];
        if (s->group != group) {
            group = s->group;
            printf("\n# Group %s: %s.\n", port_switch_groups[group].name, port_switch_groups[group].title);
        }
        printf("\n# %s.\n# A change takes effect %s.\n%s = %s\n", s->title, when_text[s->when], s->name,
            port_switch_on[index] ? "on" : "off");
    }
}
