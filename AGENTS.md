# AGENTS.md

A byte-exact matching decompilation of the USA PlayStation release of *Final
Fantasy Tactics* (`SCUS-94221`). Every game function is C that compiles to the
original bytes, except the routines the original programmers wrote in
assembly, which are `.s` files that assemble to them. The build without an
edition is that original disc, byte for byte, and stays so. The same source
also builds editions (`target/editions.yaml`): the Developer's Cut
(`EDITION=dc`) changes retail behavior behind options, each change beside the
original code it replaces, and the Enhanced Edition (`port`) builds the
Developer's Cut as a native program for other machines. The work now is making
the C better (names, types, structure) without changing a byte of the
original, adding changes under the rules of "Changes under an option", and the
port under the rules of "The port".

## Linked libraries

Linked Psy-Q, runtime/startup and Suzuki library reconstructions are normal
repository source. Keep public SDK entry-point names, use `include/psx/`, and
put one reconstructed function per file under `src/lib/psyq/<library>/`.
Register it in the original module's `target/` configuration with an explicit
`source:` path. A routine or global with no established SDK name is
`psyq_<lib>_…` or `g_psyq_<lib>_…`. LIBGS (WORLD) is `src/lib/psyq/libgs/` and
LIBPRESS (OPENING) `src/lib/psyq/libpress/`. The Suzuki sound driver, its four
heap routines included, is `src/lib/suzuki/` under `suzuki_` names, declared in
`include/psx/suzuki.h`.

Library C has the same byte-exact requirements as game C. Every completed
function must match all original bytes; unmatched drafts stay in ignored
`build/`. Generate hashes only from original bytes through `make checksums`
(an edition's `dc_hash` alone comes from compiled code: see `editions.yaml`
below). Never weaken checks, accept mismatches, or change a hash to bless
edited code.
Use `make library-diff ARGS="--name=NAME --source=build/.../NAME.c
--addr=0xADDRESS --size=BYTES"` for scratch candidates before integration; it
uses the normal historical compiler pipeline without modifying target metadata.

Library headers and sources must never include `fft/` game headers. Move
shared library declarations to the library that logically owns them; game
headers may consume those declarations. Startup declares the program's `main`
as an external runtime contract. Keep ordinary declarations and driver
internals together; isolate or localize architectural register views so an
ordinary include cannot reserve CPU registers in unrelated callers.

Keep useful behavior and matching constraints in source comments and
`QUIRKS.md`, not research diaries or duplicate inventories. Retain a register
pin or empty assembly barrier only when it implements a real architectural ABI
or its removal changes the original bytes. Re-measure speculative workarounds
and remove those that prove unnecessary. Document uncertainty honestly.

These files implement the original PS1 behavior. BIOS firmware remains
external; linked BIOS veneers and hardware helpers are reconstructed here.
Game media, SDK archives/objects, extracted binaries and copied table dumps
remain excluded. Never modify `meta/`.

## Target

- Input: `scus-94221.bin` at the repo root (raw Mode 2/2352, 541,315,152
  bytes, SHA-256 `29e63bb6d2e7b842fe87f7c0ee03b7076681c34bcc47095cca27ec53236bf4f9`).
- Output: `build/disc/output-scus-94221.bin` + `.cue`, byte-identical to the
  input. These constants live in `tools/target.go`.
- Never add, stage or embed game media, extracted files, build output,
  proprietary SDK material or text copied from outside references (wikis,
  guides). `meta/` is the user's private reference folder: never modify it.

## Layout

| Path | Contents |
|---|---|
| `src/<module>/` | One C file per function, named after it (a `.s` file for an original hand-written routine, with the C twin only the port compiles beside it) |
| `src/shared/<subsystem>/` | Proven shared implementations: one source compiled at every original entry that runs it, bound per module with `source:` and `source_symbol` in `target/` |
| `src/lib/psyq/<library>/`, `src/lib/suzuki/` | Byte-exact library reconstructions, registered with explicit `source:` paths in their original module |
| `src/port/` | The native port's CMake project (`CMakeLists.txt`), a toolchain file per target (`cmake/`), its platform layer (the program's `main.c`, a run's script, `run.c`, and its replay of a trace, `replay.c`, the switches of the Developer's Cut's changes, `changes.c`, and the settings that turn them, `settings.c`, the game's reset, `reset.c`, and threads, `threads.c`, the PS1's memory, `memory.c`, and divisions, `divide.c`, the calls between the game's code and the rest on 64-bit Windows, `bridge.c`, and the loader of the player's disc, `loader.c` with `disc.c` and `sha256.c`) and the platform's tests (`test/`) |
| `include/fft/` | Module headers (`main.h`, `world.h`, `wldcore.h`, `open.h`, `effect.h`, `event_<overlay>.h`), BATTLE's subsystem headers (`battle_<subsystem>.h`, all included by `battle.h`) and shared type headers (`data.h`, `gfx.h`, `map.h`, `memory.h`, `menu.h`, `menu_script.h`, `script.h`, `sound.h`, `thread.h`, `unit.h`), plus `disc.h` and `ram.h`, generated from `target/disc.yaml` and `target/ram.yaml`, and `port.h`, what the port's platform gives the game's code |
| `include/psx/` | Psy-Q SDK, library and PS1 hardware declarations (keep SDK names and signatures) |
| `target/*.yaml` | Every disc module: functions with hashes, data names, libraries, regions |
| `target/disc.yaml` | The disc's file system: every directory, file and dummy at its sector, with sizes and dates, never bytes |
| `target/ram.yaml` | The RAM the modules load into: each window with its modules and what bounds it, and the windows resident together |
| `target/editions.yaml` | The build options sources test with `#ifdef` and the editions that combine them; the build without an edition is the original disc |
| `target/edits.yaml` | The bytes an option changes in place in a module's data or a disc file, each with the hash of the original bytes it replaces |
| `target/switches.yaml` | The switches with which the port turns the Developer's Cut's changes on and off at run time, by group |
| `target/port.yaml` | The C sources the native port cannot compile yet, each with the reason |
| `tools/` | Go tooling (its own module), rebuilt from the working tree on every `make` call, and the emulator scripts of `make smoke`, `make scenario` and `make trace`: what their runs share (`emulator.lua`), their own (`smoke.lua`, `scenario.lua`, `trace.lua`), the scenarios (`scenarios/`) and the runner (`emulator.sh`) |
| `QUIRKS.md` | Index of retail bugs and code that looks wrong on purpose |
| `CODEBASE.md` | Architecture guide: disc modules, boot and game loop, engine services, how to find things |
| `docs/` | Hand-written mechanic pages and guides; `make map` copies them into the map vault |
| `external/psyz` | Our fork of PSY-Z, the Psy-Q SDK's interface for other machines: a git submodule only the port builds; of its own submodules it needs `external/SDL` |
| `build/` | Ignored: extracted disc, caches, outputs, scratch work |

| Module | File | Load | Role |
|---|---|---|---|
| main | `SCUS_942.21` | `0x80010000` | Resident executable (`load: 0x8000f800` covers the 0x800-byte header) |
| battle | `BATTLE.BIN` | `0x80067000` | Battle engine |
| wldcore | `WORLD/WLDCORE.BIN` | `0x80067000` | World core, runs with WORLD |
| world | `WORLD/WORLD.BIN` | `0x800e0000` | World map, menus, event scripts |
| opening | `OPEN/OPEN.BIN` | `0x80067000` | Opening and title |
| event-* | `EVENT/*.OUT` | `0x801bf000`… | Menu screens run with BATTLE (`target/event.yaml`) |
| effect-* | `EFFECT/E*.BIN` | `0x801c2500` | 110 ability effects run with BATTLE (`target/effect.yaml`) |

File offset = address − `load`. Linked library ranges are declared under
`libraries:`. The linked Psy-Q and startup functions, LIBGS (WORLD), LIBPRESS
(OPENING), and Suzuki sound driver are reconstructed C. This includes the four
Suzuki heap routines at `0x8001423c`–`0x8001442c`, which use the original
`-G8` profile and `$gp` binding. Original padding, tables and executable
patch templates remain data in their original modules, except a template
that holds an address split over two instructions, which is a `.s` so the
link moves the address (LIBCARD's two). `target/*.yaml` is
authoritative for each function's source, address, size, profile and hash.

## Commands

```sh
make bootstrap             # build the Docker image (extracts the BIN if present)
make check [MODULE=x]      # compile and compare with target/ hashes; no BIN needed
make build [MODULE=x]      # link each module whole from its objects and the bytes between them, taking each name another module places from that module's link (a second pass); compare with the original file (function hashes without the BIN, the data bytes then zeros); fail on an image past its RAM window and print each window's room; every module with the BIN also builds the disc in build/disc and checks its sha256
make build SHIFT=16        # a test disc in build/shift: every module's image opens 16 bytes (break instructions) at its start, MAIN pads to whole sectors and a file that outgrows its sectors moves; fail on a word that changed unexplained (needs the BIN)
make build EDITION=dc      # an edition of target/editions.yaml (dc: the Developer's Cut): every source preprocessed with its options (-DFIX_BUGS ...), outputs and disc under build/dc; build and check run its change guard first, and build moves everything after a changed function that grows and writes the data edits of its options (see editions.yaml and edits.yaml below); check, warnings, decl-check, diff, checksums, smoke and patch take EDITION too, and the commands that check the original disc refuse it
make build EDITION=port    # the native port (the edition port), in the port's image: target/'s C sources compiled by CMake for Linux and Windows, 32-bit and 64-bit (the targets linux32, linux64, win32 and win64) into build/port/<target>, with PSY-Z and SDL3 from external/psyz (fetched when missing), apart from the Psy-Q libraries' sources PSY-Z replaces (all but those tools/port.go's portPsyqSources names), and with the routines in assembly by their C twins; fails on a source that does not compile and on one target/port.yaml lists that does; then gives each function row whose C it compiles its own copy of its source's object, two for a row an option changes (the source compiled a second time with PORT alone, as the original game has it), its names bound as the PS1 link binds them (build/port/<target>/rows), and writes in build/port/<target>/link each global that code uses at its PS1 address (globals.ld), a trap for each function a module names in a module never in RAM with it and a stop for each function the port has no body for yet (traps.c), each row's function for the loader and a jump to the version picked for each changed row (native.c), for win64 a bridge to each function outside the game's code that it names (bridges.c) and what has no body yet (report.txt), and links them with PSY-Z, SDL3 and src/port/ into the program build/port/<target>/fft_port, whose data must not be executable and whose game's code must lie apart, once the types both include/psx and PSY-Z define are laid out alike (build/port/<target>/abi/report.txt), and refuses it when a function PSY-Z gives the game takes or returns 8 bytes where the game's code has 4, and for win64 when a bridge does not pass what its function takes or the game's code subtracts pointers in 8 bytes in a function not listed as read; then builds the tests of src/port/memory.c's fault handler, over each form of memory access through a register in the game's code (build/port/<target>/test/memory_forms.h) and a thread past its stack's end, of the port's C of what the game has in assembly, of its divisions and of the libraries' C it compiles, each piece against the PS1's words (build/port/<target>/test/twin_code.h), and of src/port/loader.c with the table it writes from target/ (build/port/loader_table.c), over a synthetic disc and over scus-94221.bin when it is at the root, with the switches on and off (over the BIN each switch that holds data edits alone, a read under way when they turn, and a small copy of it altered under one edit at a time, whose switch must then skip all its edits of that file), and runs them; checks the program's settings, each switch of target/switches.yaml turning its own functions and data edits and no other, and its settings file read and written; and runs the program over the same discs, which must reach the game's main and stop there over the synthetic disc (`--stop-at-main`), and over scus-94221.bin reach the title's menu (`--stop-at open_title_update_menu`) within 9000 frames, once without input, once tapping Start and once as the original game (`--original`) tapping Start, and write the picture the TV shows there (`--shot`, build/port/<target>/title.png, title-start.png and title-original.png), which must equal the emulator's of `make smoke EDITION=dc` (of `make smoke` for the original game) pixel for pixel in the PS1's 15-bit color when that is there, on linux32 and linux64 (a Windows target's programs run on Windows, in CI); PORT_TARGET=linux32 (or linux64, win32, win64) builds one target
make patch-check [MODULE=x] # cross-check make build the way the disc was built before the link: each function compiled alone and written over a copy of its original module image, every copy identical, and every module's copy makes the disc in build/patch/disc, sha256 checked (needs the BIN)
make extract               # extract the BIN (build/checksums/diff do it on demand)
make checksums             # refresh hashes from the ORIGINAL bytes only (functions and data edits)
make checksums EDITION=dc  # the dc_hash of each function the Developer's Cut changes, from the code it compiles, after the change guard (no BIN)
make patch EDITION=dc      # build the Developer's Cut, then the xdelta3 patch from scus-94221.bin to its disc in build/dc/release, with a cue sheet for the patched image and a README.txt of both images' size and sha256; the patch has no secondary compression, so every VCDIFF patcher reads it, and make patch applies it to a temporary copy and checks the sha256 (needs the BIN)
make check-config          # validate target/, sources and declarations
make config-fmt            # rewrite target/*.yaml in canonical form
make decl-check            # fail on calls to undeclared functions (the build's -w hides them)
make declarations          # report conflicting declarations in detail
make symbols ACTION=rename-function|rename-global ARGS="--old A --new B"
make share-audit [MODULE=x] # report shared C implementation candidates as JSON
make twins [MODULE=x]      # group functions identical under renames across modules (needs the BIN)
make trial TWINS=t0001     # compile each twin's source at the others' entries (or MODULE ENTRY SOURCE)
make unit-check [MODULE=x] # compile each original translation unit whole from its members' sources
make smoke                 # boot the original and the shifted test disc in PCSX-Redux (PCSX_REDUX=path) from tools/smoke.lua: a new game through Orbonne (ATTACK.OUT, an effect file's code) to the save screen, then Continue through Gariland to the world map's formation screen, each checkpoint checking the code in RAM; logs and screenshots in build/smoke, about 50 minutes (after make build and make build SHIFT=16); EDITION=dc boots the Developer's Cut disc alone, in build/dc/smoke, about 25 minutes (after make build EDITION=dc)
make trace [SESSION=s]     # record one of make smoke's sessions in PCSX-Redux from tools/trace.lua, for the native port's comparison with the emulator, which ran each session byte for byte the same way every time it was measured: SESSION=orbonne (default; a new game to the first battle's main loop, about a minute), new-game (to the save, about 18 minutes) or world-map (after SESSION=new-game: Continue from its save through Gariland to the world map's formation screen, about 17 minutes), on the original disc (after make build) or with EDITION=dc on the Developer's Cut's (after make build EDITION=dc); the RAM's and the scratchpad's words that changed at each of the game's waits for the vertical blank (VSync(0) or VSync(n > 1)), each interrupt (vertical blank, sound tick, SPU, CD sector, the movie's MDEC) in the order it landed among the game's calls the port also makes (rand, PadRead, the sound driver's entries and the CD's commands, each with its return, the stream's StUnSetRing, the CD's polls, VSync(1)) and what the pad, the polls and VSync(1) returned; the report checks both files, compresses them and writes trace.txt (the format's version, disc, emulator, counts, each file's sha256), and fails when a trace of the same version, disc and emulator differs from the previous one; in build/trace or build/dc/trace, never committed (the RAM holds the game)
make port-route            # after make build EDITION=port: the linux32 program (PORT_TARGET=linux64: the 64-bit one) over scus-94221.bin takes make smoke's route, a new game through Orbonne (Wait on each turn, Cure 4's effect file) to the save on a memory card image, then Continue from it through Gariland (its deployment filled, Auto-battle on each turn) to the world map's formation screen, which it then leaves and opens again with the switch full-screen-width off, so its last column must go from drawn to black; the title's and the first battle's pictures must equal make smoke EDITION=dc's, the others print how many pixels differ (the port's CD loads faster, so its battles part from the emulator's); about 11 minutes, outside CI; output, pictures and card in build/port/<target>/route
make port-replay [SESSION=s] # after make trace EDITION=dc [SESSION=s] and make build EDITION=port: the linux32 program (PORT_TARGET=linux64: the 64-bit one) over scus-94221.bin follows the trace (--replay) on PSY-Z's replay clock, doing what the session's script did beside it (new-game: Cure 4's effect at the first effect request, a new card in slot 1; world-map: the card its trace's run started with): each interrupt comes where the trace placed it among the game's calls (one inside a driver entry or a CD command right after it), each call the trace has must come from the same function, with the same arguments where the trace records them, and the pad, the CD's polls and commands and VSync give what they gave the emulator; it fails where the game parts from the trace, then compares the RAM at each wait with the trace's through the two discs' links and lists the words that differ, leaving out what the port keeps otherwise (code and function words, the kernel's area, the stacks and threads' registers, the variables of the Psy-Q libraries PSY-Z replaces, what a routine in assembly keeps, a read in progress and its bytes past the module's file, free heap cells and a taken one's words until the game writes them, the movie decoders' output, a copy of what a local the game leaves unset held, in a record or in a primitive of a packet area, what a module no longer in RAM left in its room as its file holds it; what else it left there is compared through its links until the game writes it) and naming each word from the first wait it differs at; outside CI; output, ram.bin, reads.txt and compare.txt in build/port/<target>/replay/SESSION; ORIGINAL=1, after make trace [SESSION=s], runs the program as the original game (--original) over the original disc's trace, in build/port/<target>/replay/original/SESSION
make scenario NAME=x       # run tools/scenarios/x.lua in PCSX-Redux on the original and the Developer's Cut disc (after make build EDITION=dc): from a memory card save in SAVES (default ~/fft-saves, never committed) to a situation, then compare the values it reads with what each disc expects; a passing run caches the situation as that disc's savestate in build/scenarios (CACHE=0 runs the setup again); PCSX-Redux 30177 (2026-11-02) loads these savestates, the build of 2026-10-03 crashes on them
make reloc-check [MODULE=x] # fail on a data word that looks like a RAM address or a disc sector and is neither relocation, disc or ram word nor value, and on a RAM address split over two instructions outside code; link each module twice shifted to check every changed word, and list the findings in build/reloc-check (needs the BIN)
make diff FUNC=f           # compare one function with the original bytes (needs the BIN)
make library-diff ARGS="..." # compare a scratch library candidate without registering it
make permute FUNC=f        # run decomp-permuter on it [DURATION=300 JOBS=4]
make test                  # vet and test the Go tooling
make map                   # write the codebase map (Obsidian vault) to build/map and keep docs/upstream-renames.tsv on the current names; ARGS=--pull-docs copies docs edited in the vault back
make warnings              # list cc1 -Wall warnings per function in build/warnings [MODULE=x]
make verify                # fmt-check, check-config, decl-check and check
make fmt                   # clang-format src/ and include/ in place
make fmt-check             # fail on any formatting drift
make shell                 # interactive shell in the image
make run                   # build and launch PCSX-Redux (PCSX_REDUX=/path on Linux)
make compile-commands      # editor compile_commands.json (host clang)
```

`MODULE` takes an id (`battle`, `event-attack`) or an alias (`attack`,
`bunit`, `equip`, `jobstts`); for `check`, `build` and `patch-check` it may
be a list, and `event` or `effect` selects every such module. `diff` and
`permute` need it only when several modules define `FUNC`. Both compile
exactly as `check` does. Every change ends with `make check` passing. Before
handing off, also run `make build` and `make patch-check` (disc exact both
ways), `make build SHIFT=16` (nothing unexplained), `make reloc-check`,
`make check-config`, `make decl-check`, `make fmt-check` and `make test`. A
change under an option also needs `make build EDITION=dc`,
`make check EDITION=dc`, `make decl-check EDITION=dc`,
`make warnings EDITION=dc` (no new warning), `make smoke EDITION=dc`, a
scenario that shows it (`make scenario`) and `make patch EDITION=dc`.

Every target runs in a fresh `docker run --rm` container of the pinned
`Dockerfile` image (its `dev` stage) as the host user, with the checkout
mounted at `/work`; the image is tagged by a checksum of its inputs, built on
first use (its last layer proves every tool runs) and rebuilt by
`make bootstrap`. It holds the old GCC `cc1` binaries (native on x86-64,
through `qemu-i386` elsewhere), maspsx, mipsel binutils and `cpp`, mkpsxiso,
asm-differ (`make diff` listings), decomp-permuter, xdelta3 (`make patch`), Go
and clang-format 22.1.8. The port builds in its `port` stage
(`make port-image`): the same image, whose GCC 12 builds for Linux x86-64,
plus its 32-bit libraries, mingw-w64 GCC 12 for Windows 64 and 32-bit, CMake
and Ninja. CI (`.github/workflows/check.yml`) runs `fmt-check`, `check-config`,
`test`, `decl-check` (also with `EDITION=dc`) and `map` in one job, `check`,
`build` and `build EDITION=dc` in four module shards, and `build EDITION=port`
in a job for each of its four targets, without the BIN, and the programs of
win32 and win64 then run in a job each on Windows; `check-config` fails unless
the shards' module lists cover every module once and the port's jobs every
target once. A pull request merges into `main` only when every job passes.
Optional overrides: `JOBS`, `CACHE=0`, `WORK_DIR`, `REPORT_ALL=1`, `DURATION`
(see the Makefile).

## target/*.yaml

One YAML document per module, plus `disc.yaml`, `ram.yaml`, `editions.yaml`, `edits.yaml`, `switches.yaml` and `port.yaml` (below); `event.yaml` and
`effect.yaml` hold many, separated by `---`. `make config-fmt` defines the canonical form (unquoted hex
addresses, decimal sizes, one flow mapping per line, sorted rows) and
`make check-config` rejects anything else.

- Header: `module`, `file` (its sector is in `disc.yaml`), `size`, `sha256`,
  `load`, `source_dir`, `profile` (module default), `links` (modules
  resident alongside).
- `functions`: `{addr, size, name, hash}`, plus `profile`, `rodata`, `asm`
  (why the routine is assembly; its source is then `<name>.s` in
  `src/<module>/`, or in its library's directory with `source`), `source` (a
  path other than the default) or
  `source_symbol` (the neutral symbol a `src/shared/` source defines) only
  when needed. `hash` is the first 16 hex digits of the SHA-256 of the
  original bytes; only `make checksums` writes it. A function an option
  changes lists its options in `change` and has `dc_hash`, the same digits
  for its code and `.rodata` as the Developer's Cut compiles them at its
  address, which only `make checksums EDITION=dc` writes.
- `data`: named addresses with no reconstruction (globals, library entry
  points). A data row inside a function names that place in the code and
  moves with it; one named with another module's prefix is that module's
  object at a fixed address. A row or import outside the image that names
  another module's object gives that module in `in`; `make build` takes its
  address from that module's link while the two are in RAM together
  (`ram.yaml` states). A row outside every image with no `in` is a fixed area
  and keeps its address. A row's `page` is the high half of its address
  that code loads as a number where no symbol spelling matches the bytes;
  `make build` asserts the row stays in that page. `imports`: names from
  overlays that linking cannot otherwise reach. `overrides`: per-function
  bindings. `regions`: bytes deliberately left original, with the reason.
- `relocations`: data words that hold an address, `{addr, to}` plus
  `offset` when the word points past the start of `to` (any name the module
  resolves, or with `in` a function or data row that module places);
  `make build` writes each word from its symbol, so it follows the
  symbol. `values`: words that look like RAM addresses or disc sectors but
  are not, `{addr, why}` for one word or `{addr, end, why}` for a range.
  Each word lies outside code and is classified once; `make reloc-check`
  fails on a word in the game's RAM that is neither, nor a `ram` word, and on
  a RAM address split over a `lui` and a use of its register outside code,
  which no data word can relocate.
- `disc`: data words that hold a file's place on the disc, `{addr, sector:
  FILE}` for its first sector (plus `offset` in sectors past it),
  `{addr, size: FILE}` for its size rounded up to whole sectors (0 when
  empty) and `{addr, extent: FILE}` for the two words in a row. `make build`
  writes each from `disc.yaml`, so it follows the file. `make reloc-check`
  checks each against the original and fails on a word that reads as a
  file's first sector followed by its size, or as one of three or more first
  sectors in a row, unless it is a `disc` word or a value.
- `ram`: data words that hold a RAM window's size, `{addr, size: WINDOW}`,
  its start, `{addr, start: WINDOW}` (a list of the windows that start there
  when several do), or its start past another window's,
  `{addr, start: WINDOW, from: OTHER}`; `make build` writes each from
  `ram.yaml`, and `make reloc-check` checks each against the original.
- `units`: the original translation units, `{addr, end, name}` plus `profile`
  when the file was not built with the module default, matched by address
  from the unit tables of the decompilation this project started from
  (`adamrt/fft_decomp`) and named with its labels. The functions in
  `[addr, end)` were one source file; each keeps its own source, and
  `make unit-check` rebuilds the unit from them.
- Linking one function binds each name it uses from its own module, then
  each `links` module in order, then main. `make build` then binds each name
  another module places at the address that module's link gave it, when the
  two are in RAM together; a name from a module never resident with it
  (WORLD's copies of BATTLE and EVENT code) keeps its target address.

`disc.yaml` is the disc: the volume, then every directory record, file and
dummy (sectors the original mastering left empty) at its first sector
(`lba`), in sector order. A file row gives its byte `size` (a `mixed` file,
an STR movie or XA audio, has 2336-byte sectors), except a module's file,
which takes its size from its module; each file or dummy ends where the next
row starts. `make build` and `make patch-check` write the mkpsxiso project from it.
A `fixed` directory holds files whose sectors other disc data stores (MAP:
the GNS rows), so they stay where they are. Every dummy is the gap between
two rows, and `make config-fmt` writes them: a file that outgrows the
sectors up to the next directory or file moves to the start of the `free`
dummy (outside a `fixed` directory), and its sectors and sizes in code and
data follow it. A file's sector or length in
code is a name `make config-fmt` writes to `include/fft/disc.h` for each one
the code uses: `DISC_SECTOR_<FILE>` is its first sector and
`DISC_SECTOR_COUNT_<FILE>` its length in sectors, `<FILE>` being its path
with `/` and `.` as `_`; `make check-config` fails when the header differs.

`ram.yaml` is the RAM the modules load into. A window runs from its modules'
load address (`addr`) to where the next thing resident with them starts
(`end`, the reason in `why`); each module, listed by id or by family
(`effect`), is in one window, starts at its start and ends by its end. A
state lists the windows resident at one time, which never overlap; two
modules are in RAM together when one state lists both their windows (two
modules of one window never are). `make build` fails on an image that passes its window's end and prints the
room each window has left; an edition's build says where that room differs
from the original's. A window's size in code is
`RAM_WINDOW_BYTES_<WINDOW>` and its start past another's
`RAM_WINDOW_START_<WINDOW>_FROM_<OTHER>`, which `make config-fmt` writes to
`include/fft/ram.h` for each one the code uses.

`editions.yaml` lists the build options, `{name, why}`, and the editions that
combine them, `{name, title, options}`. A source tests an option only as
defined or not (`#ifdef`, `#ifndef`, `defined()`), and `make check-config`
fails on a conditional that tests a name neither the code `#define`s nor
`editions.yaml` declares. With an edition, `make check`, `make build` and
`make checksums` first run its change guard: a function that compiles
differently with one of the edition's options lists exactly those options
in its `change`, each alone, and each option it lists changes it. The guard
compares the preprocessed text, then the relocatable objects (loaded
sections, relocations by symbol name, global symbols); a function whose
source and headers never name an option is not compared, and a routine in
assembly takes no `change`. An edition's `make build` lets each module's
layout flow: a changed function keeps its address, and when it grows every
piece after it moves by the growth rounded up to 16 bytes; one that shrinks
keeps its slot, the rest of a slot is `break` filler, and a new `.rodata`
follows its function's `.text` (its `dc_hash` covers it). Each name another
module places follows, the disc is fitted to the grown files, and every word
of the image must equal the original's or be a relocation that names, through
the address maps, what it named before. A data row inside a changed function
(other than a second name for its entry), a literal two functions share that
a change rewrites, a row bound inside code that moves, a file whose sector or
length the code names that would move, a new global or function and an image
past its window each fail with the reason.

`edits.yaml` lists the data edits, the bytes an option changes in place:
`{module, addr, bytes, option, switch, hash, why}` in a module's bytes between
functions, or `{file, offset, ...}` in a disc file that is not a module.
`bytes` are the new bytes, two hex digits each, and `hash` is the hash of the
original bytes they replace, which only `make checksums` writes, so the
repository holds no disc bytes. `switch` is the port's switch that applies it. An edition's `make build` writes the edits of
its options, a file's in a copy under `build/<edition>/files` that its disc
takes, and its word check expects their bytes. With the BIN it fails on an
edit whose original bytes have another hash or already hold its bytes, and on
a word an edit makes read as an address, a disc sector or a split address
(`make reloc-check`'s rules). `make check-config` fails on an edit in code (a
function, its `.rodata`, a region other than `data` or `padding`, MAIN's
header), past its file's end (a table that grows is not an edit), over a
relocation, disc or ram word or another edit, on a module's file given by
offset, on a `mixed` file, on a whole word that reads as a RAM address and on
an option no edition builds.

`switches.yaml` lists the switches with which the port turns the Developer's
Cut's changes on and off while the game runs: the groups, `{name, title}`, and
the switches, `{name, group, when, title, functions}`. On, a switch gives its
`functions` the Developer's Cut's version and applies the edits of
`edits.yaml` whose `switch` names it; off, the game has the original's. `title`
says what the game does with it on, and `when` when a change of it takes
effect, read from the code that uses it: `now`, `battle` (the next battle at
the latest), `screen` (the next time its screen opens), `load` (the next time
the game reads its file) or `restart`. Functions that one entry of `QUIRKS.md`
fixes together are in one switch. The group `difficulty` holds what the battle AI decides,
save `two-weapon-kinds`, in `rules`, since no unit of the ENTD can hold two
kinds in the ENTD's own equipment. When an edition builds `PORT`,
`make check-config` fails on a changed function or an edit that is not in
exactly one switch, on a switch that holds neither or a function no option
changes, and on a name given twice or without a title. No PS1 disc reads the
file: a PS1 edition's options are always on.

`port.yaml` lists the C sources the native port cannot compile yet,
`{source, why}`, each until its port code under `PORT` exists.
`make check-config` fails on a listed source the port does not compile (a
routine in assembly, a Psy-Q library's PSY-Z replaces, none of a function's), on one listed
twice or without why, and on the file when no edition builds `PORT`;
`make build EDITION=port` fails on any other source that does not compile
and on a listed one that does.

To add a function: write `src/<module>/<name>.c`, add its `functions` row and
any new `data` rows, then `make config-fmt`, `make checksums`,
`make check MODULE=…`, `make build`. Rename with `make symbols` so sources,
headers, comments, `target/`, the file name and the Markdown documents change
together.

## Compiler profiles

Default: GCC 2.6.3 `-O2 -G0`, soft-float R3000, ASPSX 2.34 via maspsx. A
module's `profile` is the toolchain its translation units were built with; a
function carries its own `profile` only where it differs:

- WLDCORE and OPENING are GCC 2.7.2 with ASPSX 2.21 and checked division
  (`gcc-2.7.2_O2_aspsx-2.21_divcheck`): a separate `mfhi` in constant
  divisions, no delay-slot fill from past an if-body join, `lui/addiu/addu`
  for an indexed global, and the zero/overflow `break` checks around each
  division. No function there needs another profile. A load through a
  `const` pointee is never reloaded after a store under this compiler, so a
  parameter or table retail reloads is not `const`.
- `-O1` and `-O0`: parts of WORLD and the CARD screen.
- ASPSX 2.21 and `_divcheck`: a few functions in BATTLE, WORLD and MAIN.
- `gcc-2.6.3_O2_G8_aspsx-2.34`: the four Suzuki CPU heap routines require
  `$gp`-relative small data with `$gp = 0x800329bc`. The measured assembler
  load-delay correction applies only to this profile; the default remains G0.

Translation units were contiguous, so profiles come in address runs. Move a
function to another profile only when it then matches with fewer levers (or
none), and prefer the profile of its neighbors.

## Code rules

- Byte-exact always: the build without an edition is the original disc.
  Never weaken a check or edit a hash to accept a mismatch. An edition changes
  only what its options declare.
- Represent only what the original game did: no abstraction, helper layer or
  scaffolding the game did not have. A macro, header or helper exists only
  when it expresses something the original contained. Code behind an option
  is the one exception.
- C, except the routines the original programmers wrote in assembly. Each is
  one `.s` file per routine and module, named after it. Its opening comment
  says which original range it reproduces and why it cannot be C (it reads or
  replaces `$sp`, saves `k0`/`k1`/`$gp` in a context switch, keeps trapping
  `addi`, runs code after its own `jr ra`, or another measured reason), and its
  `functions` row carries that reason in `asm`. Only a range no C spelling
  under the pinned compilers reproduces becomes `.s`: a `handwritten` region,
  or a `blocked` one, whose comment then says it was probably C. A game routine
  that reads or replaces `$sp` is `.s` as well, since C reaches `$sp` only
  through a register pin. Addresses in a `.s` are symbols, never numbers. Each
  routine has a Port debt entry under "Hand-written assembly" in `QUIRKS.md`,
  because a native build needs a portable C twin. `make check-config` checks
  each of these and fails on a region left over a routine that has its source
  and on a handwritten or blocked range no function covers.
  Instruction-emitting inline asm remains in the hand-written thread, copy
  and text helpers, whose C for the port is beside it under `PORT`, and the
  PS1 hardware/ABI helpers in `include/psx/`.
  Library algorithms stay C; each hardware instruction or register constraint
  must have a measured PS1 dependency or byte-exact ABI reason.
- Typed access: structs and named fields, never raw offsets such as
  `*(s16*)((u8*)x + 0x218)`. Add a missing field to its shared header with a
  provisional name. A raw offset, cast, register pin or empty asm barrier stays
  only when the clean spelling provably changes the bytes, with a one-line
  comment saying so. A RAM address is never a number in code: code names its
  symbol, and a fixed area outside the module images is a `#define` in its
  module header's memory group; `make check-config` fails on any other.
- Ordinary C: named fields, direct assignments, conventional loops. Remove a
  redundant local unless a named temporary reads better (a long call or index
  expression, a value used more than once, a step that deserves a name).
- Names carry the module prefix (`battle_`, `world_`, `wldcore_`, `open_`,
  `main_`, `<overlay>_`; globals `g_battle_`, …). Unknowns stay
  `func_ADDRESS` or `D_ADDRESS` until the code supports a name, and a name
  that rests on thin evidence says Provisional in its comment. Unnamed
  struct members are `_unknown_XX` (code accesses it, meaning unknown),
  `_unused_XX` (no source accesses it by name) or `_padding_XX` (alignment
  or size filler, with an inline comment saying which), where XX is the
  hex offset in the member's own struct, zero-padded to the same width
  throughout the struct. `make check-config` fails on any access to an
  `_unused_` or `_padding_` member. snake_case; `_t` struct and `_e` enum
  typedefs whose tag repeats the name without the suffix; a size assert of a
  project type is named after it (`battle_stats_size_must_be_448`); uppercase
  enum values; `_init_`, not `_initialize_`. Decimal for counts and ordinary enum values,
  hex for flags and encoded values. A `src/shared/` source defines the neutral
  name its rows' `source_symbol` gives; each module's row keeps its module name
  where the module names that entry. `include/psx/` keeps SDK names. Header guards
  use descriptive header/path names without an `FFT_` prefix. A library
  header groups its SDK interface and reconstructed driver internals together;
  register-reserving ABI helpers stay in focused separate headers.
  In partial SDK/BIOS views, a field absent from this game's accesses remains
  `_unknown_XX`; use `_unused_XX` only when broader library/BIOS evidence proves
  it unused. Proven register spacing and alignment remain `_padding_XX`.
- Fixed point is 1.3.12 / 20.12 with 1.0 = `ONE` (4096, `psx/libgte.h`), also
  one full rsin/rcos turn. Write `ONE` for 1.0; `>> 12` rescales after a
  multiply. A name that states a fixed-point format says `qN` for N fraction
  bits (`battle_effect_lerp_q8`, `menu_lerp_q12`).
- One declaration per symbol, in its header. `make check-config` fails on
  conflicting declarations. Globals and prototypes go in the header of their
  name's module prefix. A type goes in the most specific module header that
  every user can see: BATTLE's subsystem header (`battle_<subsystem>.h`) for
  BATTLE and its overlays (whose headers include `battle.h`), `world.h` for
  WORLD, WLDCORE and OPENING, and a shared type header only when both families
  use it. A subsystem header includes its own dependencies, not the module
  umbrella. Two exceptions: `main_` types stay
  in `main.h`, and MAIN-only table or unit records (item, ability, job,
  party, ENTD) sit with their siblings in `data.h` and `unit.h`. A `volatile`
  or otherwise one-function view of a global stays local to that source
  file, with its reason. A source file includes its own
  module header, plus another module's header when it calls into that module
  (MAIN and WORLD code calling BATTLE functions, for example). `main.h`
  includes the shared type headers. A header starts with its guard, then a
  short comment saying what it declares, then its includes. Each header groups its declarations under
  short lowercase subsystem labels (`/* ai */`), types first, then globals,
  then functions. A comment and a blank line after each label say what its
  block holds.
- Comments: a short summary above every function (what it does, in a line or
  two), then only the rationale needed to read the code. State facts, not
  history, in American spelling. Record retail bugs and caller/callee
  disagreements with one line in `QUIRKS.md`. Reference library material
  validates our interfaces; never copy its implementations or comments into
  the repository.
- Trace casts, shifts, masks and unions through their readers and writers
  before changing a type. Keep genuine encoded data and format-dispatch
  boundaries; do not invent overlays or split records without evidence.
  Prefer concrete records and named fields over raw union views when the
  accesses support them; keep genuine alternate layouts, and never move a
  union's uncertainty into casts or byte arithmetic.
- `const` only for genuinely read-only inputs, checked at every caller under
  its historical compiler profile (see WLDCORE's reload rule above).
- Shared-source consolidation (`src/shared/`) keeps every original address and
  call binding, with no runtime wrappers or invented alias machinery; each
  entry still compiles with its own profile and bindings.
- Run `make fmt` after editing C or headers, then `make check`: cc1 emits
  line notes, so formatting can change the bytes.

## Changes under an option

A change to what the original disc does lives in the same source, behind an
option of `target/editions.yaml`, and the build without an edition still
compiles the original:

- C behind one option: `#ifdef FIX_BUGS` with the new code and `#else` with
  the original code untouched, or no `#else` when the change only adds code.
  One option per conditional, none nested; the original branch never changes.
- Above the conditional, a one-line comment says what the edition does and
  cites `QUIRKS.md` (`make map` reports a comment that cites it about a
  function it does not name).
- The function's row lists the option in `change` and has its `dc_hash`
  (`make checksums EDITION=dc`). A data change is an `edits.yaml` row, never
  a table rewritten in C.
- The port turns the change on and off: its functions and edits go in a switch
  of `switches.yaml`, a new one unless an entry of `QUIRKS.md` fixes them
  together with one that has a switch.
- The `QUIRKS.md` entry stays, still describes the retail code and ends with
  "Fixed under `OPTION`: what the edition does." `make check-config` fails
  when a changed function has no entry that names it in backticks (its name,
  its source path or its file name) with that marker for each option of its
  change, and on a marker whose option `editions.yaml` does not declare.
- A change keeps the function's historical compiler and adds no warning in
  any edition (`make warnings` and `make warnings EDITION=dc`). A global or a
  function the original lacks has no place yet: the edition's link refuses
  it. A change to the memory card format, or to a retail behavior players
  rely on, waits for the maintainer's decision.

## The port (`PORT`)

The Enhanced Edition (`port`) is the Developer's Cut built as a native
program for other machines: its options are the Developer's Cut's and
`PORT`. It reads the game's data from the player's BIN at run time, so no
game data enters the repository or the executables. No PS1 edition builds
`PORT`, so code under it never reaches a disc, and every change still ends
with both discs byte-identical. The PS1 commands refuse the port edition;
`make build EDITION=port` builds it.

- `PORT` changes how the game runs, never what it does: rules and content
  are the same in both editions, and a change to them goes under `FIX_BUGS`
  or `IMPROVEMENTS`. Under `PORT` go the platform (memory, video, sound, CD,
  pad, card, threads) and the port's own presentation and settings.
- Game C behind `PORT` follows "Changes under an option": `#ifdef PORT` with
  the new code and `#else` with the original untouched, one option per
  conditional, none nested, and a one-line comment above it that cites
  `QUIRKS.md` when an entry describes the retail code. Code under `FIX_BUGS`
  or `IMPROVEMENTS` is new, so it is written portable, never with `PORT`
  inside it. A rewrite the port needs goes under `PORT`, which leaves the
  Developer's Cut as it is.
- A function's `change` lists only options a PS1 edition builds. `PORT`
  changes no disc, so no row lists it and it has no hash. An entry of
  `QUIRKS.md` the port resolves keeps describing the retail code and ends
  with "Fixed under `PORT`" and what the port does; whatever is found to work
  only on the PS1 gets an entry.
- The platform layer is `src/port/`, which the checks of the game's C (the
  source inventory, declarations, RAM addresses as numbers, conditionals)
  skip. Third-party code (our PSY-Z fork, `external/psyz`, its branch
  `fft-decomp`) is a git submodule that only the port builds; the port
  takes the fork's PS1 mode (`PSYZ_PS1_PRIMS`), whose primitives and
  ordering tables keep the PS1's layout, a tag of one word whose 24 bits
  address the next, as the game's code builds them. Code under `PORT` and
  in `src/port/` may add functions and globals the original lacks; the PS1
  editions' link still refuses them.
- The port compiles the game's C with GCC as `gnu89` with the project's
  headers alone, and as the PS1 build runs it: `char` unsigned and common
  symbols (the PS1 compiler's flags), signed overflow wrapping (`-fwrapv`,
  the R3000's arithmetic), no strict aliasing, a null test kept after a read
  through its pointer (`-fno-delete-null-pointer-checks`, a pass GCC 2.6.3
  lacked), an access through a pointer the compiler finds null left in the
  code, not made a trap (`-fno-isolate-erroneous-paths-dereference`, another),
  each call returning to its caller (`-fno-optimize-sibling-calls`,
  as GCC 2.6.3 made no sibling calls, so a return address names the caller
  the replay checks), each loop running every pass its source asks for,
  past the end of an array a type declares (`-fno-aggressive-loop-optimizations`,
  a pass GCC 2.6.3 lacked: a record of the game's that ends in a `[1]` array
  holds more), each local the source leaves unset starting at 0, the same on
  every machine (`-ftrivial-auto-var-init=zero`; where the code uses the
  register or stack word the PS1 has there, it sets that value under `PORT`),
  and on Windows GCC's bit-field layout
  (`-mno-ms-bitfields`), which the size asserts check.
  The Psy-Q libraries' interface comes from PSY-Z, which gives the
  hardware, the BIOS and the system; of their sources the port compiles only
  the code that computes or fills memory and reaches the hardware through
  PSY-Z's functions (`portPsyqSources` in `tools/port.go`: the primitives,
  LIBGS, every function of LIBGTE the game calls, on PSY-Z's GTE, the font,
  `bcopy`, `bzero` and LIBCD's stream, the ring `CdRead2` fills from PSY-Z's
  drive), whose bytes
  the PS1 build proves, each under `PORT` where it reaches the hardware or
  the BIOS itself. `make build EDITION=port` compares, for each target, the
  layout of each type both `include/psx` and PSY-Z's headers define, field by
  field from their debug information (`tools/port_abi.go`), and fails on one
  they lay out differently, save one `portABIViews` lists with why: the same
  bytes split otherwise.
- The port is a 32-bit program and a 64-bit one, on Linux and on Windows, which
  a release names `x86` and `x64` (`v3.2_x86`, `v3.2_x64`), from the same C:
  on x86-64 GCC's `-mx32` gives the game's code the PS1's 4-byte pointers and
  `long` in ordinary 64-bit objects, and an `s32` still holds an address. No
  source of the game's tests the width; what depends on it is written to hold
  in both programs (`FntPrint` takes its arguments through `psx/stdarg.h`,
  `suzuki_sound_alloc` casts its pointer differences to 32 bits). Everything
  the game's code touches lies in the low 4 GiB, and its own code in the low
  2 GiB. The
  platform layer, PSY-Z and SDL3 are plain 64-bit code, where a pointer is 8
  bytes: in our fork's PS1 mode a pointer in a record of the SDK's is a 4-byte
  word (`PSYZ_WORD_POINTER`), and the `long` of a function the game calls a
  `psyz_long`, of 4 bytes. `make build EDITION=port` fails on a function PSY-Z
  gives the game that takes or returns 8 bytes where the game's code has 4
  (`checkPortPsyzFunctions` in `tools/port_abi.go`).
- On 64-bit Windows (`win64`) the game's code and the rest of the program call
  functions in two ways: GCC gives code with 4-byte pointers the System V
  convention alone (`-mx32 -mabi=sysv`), and Windows, PSY-Z, SDL3 and the
  platform layer use Microsoft's. The game's code reaches each function outside
  it through a bridge the build writes (`bridge.NAME`, `link/bridges.c`, with
  the macros of `src/port/bridge.h`), PSY-Z calls the game's back through
  `src/port/bridge.c`, and the platform layer calls and defines the game's
  functions as `PORT_GAME_CALL`. The build fails on a bridge that does not pass
  what its function takes; `portBridgeKinds` in `tools/port_link.go` lists those
  that take a function to call back or any number of arguments.
- `sizeof` and the difference of two pointers have 8 bytes for that compiler,
  and 4 on the PS1 and the other targets. The build gives `sizeof` 4 there and
  fails on a function of the game that computes in 8 signed bytes and that
  `portWideFunctionsRead` in `tools/port_abi.go` does not list: cast the
  difference to 32 bits, or read it and list the function with why.
- A division gives the R3000's result, by zero and for 0x80000000 / -1 too:
  the assembler macros of `src/port/divide.h`, which the build includes in
  every source of the game, make each x86 and x86-64 division a call to
  `src/port/divide.c`. Game C needs nothing under `PORT` for one, save a form
  the compiler works out without a division (`divide.h` lists them). `make build
  EDITION=port` fails on a division left to the CPU, and the twin test
  compares the forms of `src/port/test/divisions.c`, which the PS1's compiler
  and the port's both build. Another CPU needs macros of its own there.
- The program holds the original game too, and turns each change of the
  Developer's Cut on and off while it runs, by the switches of
  `target/switches.yaml` (`src/port/changes.c`). Each source an option changes
  compiles twice, with the edition's options and with `PORT` alone, and each of
  its rows gets a copy of both (`NAME.changed`, `NAME.original`); `NAME` itself
  is a jump to the one the switch picks, so callers and data words follow the
  pick from their next call. The loader applies a data edit when its switch is
  on, and a read of a file keeps to its end the edits it began with, so a
  compressed text never mixes the two; what the game already has in RAM stays
  until it reads the file again. So the code after `#else` runs in the port as
  well: where it uses what the PS1 leaves in a register or on the stack, a
  `#ifdef PORT` of its own before the option's conditional gives it, and the
  entry's "Fixed under `PORT`" says "without that change".
  `make port-replay ORIGINAL=1` compares the program with every switch off
  with the original disc.
- The settings are a text file, `settings.txt` beside the program, then the
  command line, which has the last word (`src/port/settings.c`): a line
  `NAME = on` or `NAME = off` for a switch, a group or `all`, the last line to
  name a switch deciding. Without the file every change is on. They never go on
  the memory card. `--set NAME=off` takes one, `--settings FILE` reads another
  file in place of `settings.txt`, `--original` turns every change off,
  `--list-settings` writes them as they stand, in the form of the file, and
  `--set-at WHEN:NAME=off` changes one while the game runs, WHEN being a frame
  or `stepN`, the end of a route's step. The tools' runs start with
  `--set all=on`, so a `settings.txt` left beside the program does not change
  what they test.
- The port links every module into one program, which the PS1 never held at
  once. Each function row of `target/` whose C the port compiles gets its
  own copy of its source's object, each name bound as the PS1 link binds it
  for that row, so a shared source keeps each module's globals. A name that
  means one thing in the game keeps it; a function name in several modules
  takes its module's (`world.sound_queue_sfx_confirm`), and a global with
  several addresses the module that gives it, with the address where one
  module gives two. Each global is its PS1 address, a constant in the
  instruction (no position-independent code), and a function of a module
  never in RAM with the caller binds to a trap that stops the game. MAIN's
  `main` is `main.main` there: `main` is the port's (`src/port/main.c`),
  which maps the memory, starts the loader and calls it. A Psy-Q function
  the port compiles is its module's (`main.SetPolyF3`), as PSY-Z defines
  the name too; any other binds to PSY-Z's of its name, to the one PSY-Z gives under a name of its
  own (`psyz_open`, `PS1_EnterCriticalSection`), or, for the C library's that
  PSY-Z leaves to the system, to the system's; never otherwise to a system
  function of its name (the game's `open` is the BIOS's, on the memory
  card's files). A function the port has no body for yet (a Psy-Q function
  PSY-Z lacks, a routine in assembly, a function of a source `port.yaml`
  lists) binds to a stop that names it and ends the program with status 4.
  The copies' code lies between two marks, the range `memory.c` takes as the
  game's code.
- The PS1's memory is the port's at its own addresses (`src/port/memory.c`):
  the RAM's 2 MiB at `0x80000000` and the scratchpad at `0x1F800000`, in a
  program that loads at a fixed base: a 32-bit one that addresses past 2 GiB,
  or a 64-bit one at `0x20000000`, past the scratchpad. An
  access to a RAM mirror (a null pointer's field, in the kernel area) faults,
  save where `memory.c` says the system holds the address, and in the game's
  code it is done again on the RAM and reported once per place; a known one
  gets its fix in C under `PORT` (`QUIRKS.md`): it reads the RAM's start
  through `port_ram_if_null`, where the loader writes the words Sony's BIOS
  leaves there (not with `--replay`). The stacks of the game's
  code lie in the 8 MiB after the mirrors (`0x80800000`), in the 16 MiB a
  list's 24-bit address reaches: the game builds primitives and ordering
  tables on them. An access past a stack's end stops the program with
  status 3.
- The loader (`src/port/loader.c`) reads the player's BIN: it loads MAIN
  into the PS1's RAM as the BIOS does, with the Psy-Q start-up's work on
  memory, and gives each sector of the BIN with
  the port's changes, the port's function in each data word that holds a
  function's address (save in the own tables of the Psy-Q libraries PSY-Z
  replaces) and the data edits of the edition's options whose switches are on.
  The edits of one switch in one file (a module's included) apply all or none:
  none when the BIN lacks the original bytes of one, since the later parts of a
  compressed text copy from the earlier ones. It checks the BIN against the table
  `make build EDITION=port` writes from `target/` (places, sizes and hashes,
  never the disc's bytes), runs a BIN that differs and says what differs: files
  missing, added, moved or resized, the modules, functions and function
  words that differ, and the edits it skips. The port never runs the disc's
  code: the PS1's RAM is not executable (`make build EDITION=port` checks the
  program), and a jump into it stops the game.
- Each routine in `.s` gets its portable C twin, `<name>.c` beside it, which
  only the port compiles; until it has one, its name binds to a stop.
  LIBCARD's two templates get none: PSY-Z gives the card without the BIOS
  code they patch. `make build EDITION=port` tests a twin against its
  routine (`src/port/test/twin_test.c`): the routine's words, from the `.s`,
  run in a small interpreter of the R3000, then the port's copy of the twin
  runs, over the same RAM, GTE and arguments, and the two must leave the
  same, or go on with the same thread. A twin that does not do what its
  routine does on the PS1 (the stack's, the reset's), does nothing or calls
  the BIOS (`bcopy`, `bzero`) is listed there instead. The test compares the
  libraries' C the port compiles in the same way: a call to another routine
  of the test runs that one's words, as does a call to one whose work the
  port's C does itself (VectorNormal's worker, whose vector comes and goes
  in registers), a call to the port's function runs it on both sides, and
  one that needs PSY-Z's GPU or the console is recorded, and both sides must
  make the same. The routine's "Hand-written assembly" entry ends
  "Fixed under `PORT`", which `make check-config` checks.
- A C function that holds MIPS instructions (`__asm__`) has the port's C
  beside them under `PORT`, and the twin test covers it in the same way. The
  game's GTE operations (`gte_…`) come from `psx/gte.h`, which takes the PS1's
  inline instructions or the port's C on PSY-Z's GTE (`psx/gte_port.h`); the
  twin test compares each one too (`src/port/test/gte_operations.c`, which
  the PS1's compiler and the port's both build).
- The port's GCC refuses what the PS1's takes: a global declared a second
  time with another qualifier (a one-function `volatile` view) and an `asm`
  operand pinned to a MIPS register. A source whose bytes need one has the
  port's form beside it under `PORT`.
- The game's code under `PORT` reaches the platform through functions named
  `port_…`, which `src/port/` defines and `include/fft/port.h` declares, and
  PSY-Z's, named `Psyz_…`. A call to an undeclared function fails to compile
  in the port.
- A thread of the game runs on a stack of its own in that window
  (`src/port/threads.c`), above a page no stack holds: the game's main
  thread, which runs the game from its `main`, on 1 MiB, each other on
  192 KiB; a fiber on Windows, a `ucontext` elsewhere, all in the program's
  one thread of the system. Its slot's saved stack
  pointer, which is the stack's top until the thread first runs, names its
  host thread, so a copy of a slot keeps its thread.
- A reset of the game goes back to the program's base and starts the game
  loop again (`src/port/reset.c`, `longjmp`), as the PS1's routine does by
  reloading the stack pointer `main` saved. A thread that resets goes to the
  game's main thread first.
- The program counts the console's time in frames (PSY-Z's
  `Psyz_ClockSetCounted`): each vertical blank the game's `VSync` waits for
  is one frame of the video mode, and the root counters, the CD drive's
  sectors and the SPU's samples come due then, on the game's thread. Where
  the game spins until an interrupt comes without calling `VSync`
  (`QUIRKS.md`), `port_spin` runs the console's time to the next one
  (`Psyz_ClockSpin`, which our fork adds), the vertical blank's as `VSync`
  gives it, and on the replay clock delivers the trace's. Nothing
  waits for the host's clock and no sound device opens, so a run shows the
  same frames on every machine, as fast as the machine runs it. PSY-Z's
  drive reads each sector through the loader at the drive's pace (75 a
  second, 150 at double speed): a data sector for `CdReady`, `CdGetSector`
  and the stream's callbacks, an audio sector of an XA read (`CdlModeRT`)
  for the SPU.
- `--replay DIR` runs the game on PSY-Z's replay clock
  (`Psyz_ClockSetReplay`, which our fork adds), the counted clock on which
  nothing comes due by itself and the MDEC output's transfer is held
  until it is ended: `src/port/replay.c` hooks the game's calls a trace of
  `make trace` records, checks each against the trace and fires the
  vertical blank, the sound tick, the drive's sector and the MDEC output's
  end where the trace placed them (`Psyz_ClockFire…`), and writes the RAM at
  each wait as the trace does (`make port-replay`); of the options below it
  takes `--battle-effect`, `--shot`, the settings (`--settings`, `--set`,
  `--original`) and the cards.
- PSY-Z draws in software (`Psyz_VideoSetHeadless`, which our fork adds):
  its rasterizer draws each command into a VRAM of its own, and the program
  opens no window, on any system.
- The program's other options script a run (`src/port/run.c`): `--stop-at
  FUNCTION` (or `MODULE.FUNCTION`) ends it with status 4 where the game
  first calls that function, `--frames N` with status 5 once the game has
  shown N frames, `--tap BUTTONS` taps the first pad's buttons in turn,
  each held 4 frames of every 24, as `make smoke` taps them, and `--shot
  FILE` writes, where the run ends with status 4 or 5, the picture the TV
  shows (the display area of the VRAM) as PNG; an option it cannot take
  ends it with status 2. A route takes `make smoke`'s steps: each `--step
  FUNCTION:BUTTONS:FRAMES` taps BUTTONS until the game calls FUNCTION
  (none: at once), then releases the pad for FRAMES frames, and the last
  step's end is status 4; `--shots DIR` writes each step's picture there,
  `--battle-wait` walks each turn menu of a player's unit to Wait and
  `--battle-effect ID` makes the first effect request play ability ID's, as
  the smoke's Orbonne session does, and `--battle-deploy` fills the
  deployment's squad and begins the battle, `--battle-auto` chooses
  Auto-battle and Save fading life on each turn and `--world-formation`
  opens WORLD's menu on the world map and chooses Formation, as its Continue
  session does. The steps reach the game's functions
  through hooks over their first bytes, written for 32-bit x86 and for
  x86-64's System V ABI.
- `--card1 FILE` and `--card2 FILE` put a memory card image in a port, the
  whole 128 KiB card as emulators keep it (`.mcd`), formatted when FILE does
  not exist; our fork's BIOS file calls and the card's raw sectors work on
  its directory and blocks, laid out as a card's, and write each change to
  FILE. Without one, a port's card is a
  directory, PSY-Z's `bu00` or `bu10`.

## Matching levers

When a cleanup changes the bytes, look here first.

- Stores ignore signedness; loads, compares, shifts and divisions don't. To
  get `lh` from a `u16` (or `lhu` from an `s16`), cast the lvalue
  (`*(s16*)&g`), not the value.
- A narrow prototype adds `andi` or `sll`/`sra` at callers; widening removes
  them. Give a parameter the type whose conversion the callers show
  (`sll`/`sra`: `s16` or `s8`; `andi`: `u16` or `u8`; none and a narrow read
  in the callee: the argument was already that narrow), in the prototype and
  the definition alike, and the casts at the call sites go. Where callers
  pass full words and the callee narrows, declare the parameter `s32` and
  narrow at its uses (one narrow local). A callee that loads a narrow stack
  parameter (`lhu 0x10(sp)`) is the first case with the right signedness, not
  a reason for an old-style definition: none is left in the tree.
- Callers and callees agree in the source. An argument every caller passes and
  the callee never reads is an `unused_` parameter; a parameter no caller
  passes is a local. A function-pointer cast at a call site is the last
  resort: try the plain call first (an "extra argument" is often only a
  register the cast forced), and state the retail fact in one line if the
  cast stays.
- A register read before any write is a local the source never assigned on
  that path: a `switch` without `default`, an early exit, a call with too few
  arguments. Declare it and leave it unset (`T x;`), with a `QUIRKS.md` line,
  rather than pinning a register or adding an `"=r"` barrier.
- A fresh `lui` for each neighboring global means separate symbols. A struct
  view gives GCC one base register and reshapes the body; keep the aliases.
- Raw offset versus field access changes scheduling (`MEM_IN_STRUCT_P`):
  re-measure after converting.
- Two single-bit tests on one `u16` (`(f & 0x100) && !(f & 0x10)`) merge into
  one word `lw`+`andi` test.
- One variable in two roles across a call forces a callee-saved register;
  split or merge variables before trying priority tricks. Read conflicts
  with `cc1 -da` (`.greg`).
- Single-set constants and temps schedule late (birthing boost); a multi-set
  variable of the same width moves them earlier.
- Any store through a pointer drops CSE of cached field loads; one store
  placed before a reload reproduces a target reload. To force a reload of
  one field, use a `volatile` lvalue on that field only.
- `count = obj->count;` before the loop is one instruction shorter than
  `i < obj->count`.
- One `volatile` access in the fall-through block stops reorg filling a delay
  slot from past the join.
- `if (x) continue; break;` gives `bnez x,next; j out`; `if (!x) break;` gives
  the inverted branch.
- A prologue that copies `$a2` before `$a1` means the loop walks a local copy
  (`p = param;`).
- A loop built from a backward `goto` has no loop notes, so loop.c neither
  hoists its constants and addresses nor strength-reduces it; a constant
  reloaded inside the target's loop body points to one. A run-once
  `do { } while (0)` emits nothing but weights its references one loop level
  deeper in register allocation.
- `switch` emits all compares (a tree under 5 cases, a jump table above), then
  the bodies; an `if` chain puts each body between compares. Write case bodies
  in the target's physical order.
- Two stores sharing one `la` base (`sw 0(v1)` / `sw -4(v1)`) point to `-O1`:
  `-O2`'s second CSE pass folds them back to absolute stores.
- A frame bigger than its spills means unused locals in the original;
  declaration order sets slot order. Eight untouched bytes are more often a
  compiler ghost: an `s16` local read both sign-extended and as 16 bits, or
  a `for` whose entry test folded away.

### Reading residue

A pin, barrier, `volatile` or `goto` usually stands for something the source
said plainly. What each has turned out to be, most common first:

- Narrower locals (`u8 mask`, `s16 code`, `u16 value`): a temp plus a copy
  plus a barrier, a pinned "copy in `$v1`", a reload after a store.
- One variable where the code has two, or two where it has one: two pins on
  one register are one variable reused (`i` holding an id before it counts);
  a `thread_id = id - 1` pinned in a callee-saved register is no variable.
  In a long function, one function-scope variable per role (one `unit`, one
  index) instead of one per block.
- Indexed access written out: `for (i = 0; a[i] != END; i++)`, `g[i].f`,
  the global named in every arm. Pointer walkers, "base + offset" cursors and
  reversed scans are strength reduction's output, not source.
- A global read directly in each argument or test instead of a local copy
  ("memory" barriers, reloads). A range written as two comparisons
  (`x < A || x > B`) reloads where a folded range test does not.
- Chained assignment `a.x = a.y = b.z = v;` for same-value stores that come
  out in reverse order or keep one base register; the same store written in
  both arms of an `if` where a fence kept it early; `p = base; p += n;` as
  two statements where a cursor keeps its own register.
- Statement and declaration order: a tied barrier after a call is the
  mask/or written before the call; exact allocation ties go to the earlier
  declaration.
- Return shapes: `if (a && b) return 1; return 0;` (a `$2` pin zeroed before
  the tests); a `?:` inside the returned expression (a temp pinned to `$2`);
  the failure `return` last; `if (c) { ...; return 0; } return 0;` (a
  constant load sitting last); a callee declared `int` that returns nothing
  (`li v0` in a delay slot after a call).
- Bit-field members and struct-typed globals: separate loads of one packed
  byte, a load kept after a struct store.
- SDK macros (`setXY4`, `setRGB0`, `setSemiTrans`, `getTPage`, `addPrim` in
  `psx/libgpu.h`): several stores on one source line.
- A `do { } while (0)` wrapper is itself a lever (a loop note doubles
  reference weights and fences scheduling); remove it with the pins it
  caused.
- `goto`: a shared `return` tail is `return` written at each place; a
  backward jump is a loop; a jump past the next block is the same condition
  tested again; bound tests to one label are case ranges; `default: common:`
  is code after the `switch`. The AI's resume dispatch
  (`switch (phase) { case N: goto stage_n; }`) is real.

When only registers differ, compute instead of permuting: `cc1 -da` writes
`.lreg`/`.greg`; local-alloc and global-alloc rank pseudos by
`floor_log2(refs) * refs / live_length` with references doubled per loop
depth, and loop.c hoists an invariant while `threshold * uses * lifetime >=
loop length` (threshold 26 with a call in the loop, 52 without, minus 3 per
value already moved).

Tolerated residue (zero-instruction only, each with a comment): the tied
operand barrier `__asm__("" : "=r"(x) : "0"(x))`, an empty `asm volatile`, a
`register … __asm__("$N")` pin, a dead local kept for frame size, and a
second link name for one address. Each is debt: try removing it, and keep it
only if removal changes the bytes.

## Improving the code

Useful work, each step verified with `make check`:

- Name the remaining `D_` globals, `func_` functions and `_unknown_`
  members from what the code does with them, and examine `_unused_` members
  (they may still be touched by whole-struct copies or another view).
- Remove register pins, asm barriers, casts and raw offsets where a natural
  spelling matches. Most pins stand for something the source said another
  way: an unset local, one variable where the code has two (or two where it
  has one), a narrower local, an unused parameter, another statement order.
- Replace artificial `goto` with the loops, `if`/`else` and `switch`
  the compiler actually produced.
- Fold adjacent globals the code proves are one record; keep separate
  symbols where the original reloads each address.
- Give `s32` handles and `void*` parameters their real types.

## Working with agents

For large tasks, split the work into disjoint files or modules and give each
worker its own scratch path under `build/`. One lead edits shared headers and
`target/*.yaml`, integrates results and runs the final `make build`. Workers
report the address range, match result and any proposed header change. Never
commit; the user commits.
