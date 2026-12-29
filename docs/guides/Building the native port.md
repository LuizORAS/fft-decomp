---
type: guide
mechanics: []
---

# Building the native port

How to build the Enhanced Edition (the edition `port`), run it over your own
disc and test it. It is for people who work on the port: the program opens no
window and no sound device yet, so a run is scripted by its options and shows
what it drew as PNG files.

`CODEBASE.md` ("The native port") says how the program is put together.
`AGENTS.md` ("The port") has the rules for changing it.

## What you need

- An x86-64 computer with Docker, `git` and `make`, running Linux, or Windows
  with WSL. The compilers for every target are in the port's Docker image. The
  build has not been tried on ARM.
- A network connection for the first build, which makes the image and fetches
  PSY-Z and SDL3 into `external/psyz`.
- About 5 GB of disk: 3 GB for the image, and up to 500 MB for each target.
- To run the game, the `SCUS-94221` BIN at `./scus-94221.bin`. The build works
  without it.
- To compare the port with an emulator,
  [PCSX-Redux](https://github.com/pcsx-redux/pcsx-redux).

## Build

```sh
make build EDITION=port PORT_TARGET=linux64
```

| `PORT_TARGET` | The program runs on | A release will name it |
|---|---|---|
| `linux32` | Linux, 32-bit x86 | `v3.2_x86` |
| `linux64` | Linux, x86-64 | `v3.2_x64` |
| `win32` | Windows, 32-bit x86 | `v3.2_x86` |
| `win64` | Windows, x86-64 | `v3.2_x64` |

`make build EDITION=port` builds all four. The program is
`build/port/<target>/fft_port`, or `fft_port.exe` for Windows. When a step
fails, its log is beside the program: `configure.log`, `build.log`,
`program.log`, or a test's `.log` (its build) and `.out` (its run).

The build also tests what it built. For a Linux target it runs the tests of
the memory, the C twins, the loader and the settings. With the BIN it then
runs the program to the title menu three times. The tests of a Windows target
run [on Windows](#on-windows).

## Run

A run writes its pictures and memory cards where it starts, so start it inside
`build/`, which git ignores. This one taps Start through the opening movie and
stops at the title menu:

```sh
mkdir -p build/run && cd build/run
../port/linux64/fft_port --tap start --stop-at open_title_update_menu --shot title.png ../../scus-94221.bin
```

`title.png` is the picture the TV would show there. The next one goes on to
the name entry of a new game, and writes a picture at each step
(`step-01.png`, `step-02.png`):

```sh
../port/linux64/fft_port --step open_title_update_menu:start:90 --step world.world_name_run_entry_screen:start:60 --shots . --frames 20000 ../../scus-94221.bin
```

The last argument is the BIN; without it the program opens `scus-94221.bin` in
the current directory. It compares the BIN with the original disc, says what
differs and runs it all the same.

Always say where a run ends. Without an end the game goes on, as fast as the
machine runs it, until Ctrl+C.

| Option | What it does |
|---|---|
| `--frames N` | Ends the run once the game has shown N frames |
| `--stop-at FUNCTION` | Ends it where the game first calls a function: a name of `target/`, or `MODULE.NAME` when several modules have it |
| `--tap BUTTONS` | Taps the first pad's buttons in turn: `start`, or a list such as `down,start` |
| `--step FUNCTION:BUTTONS:FRAMES` | Taps the buttons until the game calls the function, then waits that many frames; up to 16 steps, and the last one ends the run |
| `--shot FILE` | Writes the picture where one of the options above ends the run |
| `--shots DIR` | Writes each step's picture in a directory that exists |
| `--card1 FILE`, `--card2 FILE` | Puts a memory card image (`.mcd`, 128 KiB) in a port, made when the file does not exist |

Without `--card1` and `--card2` the cards are the directories `bu00` and
`bu10`, made where the run starts. The comment at the top of `src/port/main.c`
has every option.

The exit status says how a run ended:

| Status | Meaning |
|---|---|
| 0 | `--list-settings`, the end of a replay, or Ctrl+C |
| 2 | It could not start: an option, the BIN or the memory |
| 3 | A memory fault, or a thread past the end of its stack |
| 4 | It reached `--stop-at` or the last `--step`, or a function the port lacks |
| 5 | It reached `--frames` |
| 6 | A replay parted from its trace |

## Turn the changes on and off

Every change of the Developer's Cut has a switch, and all start on. From the
repository's root, write the list to `settings.txt` beside the program, then
edit it:

```sh
build/port/linux64/fft_port --list-settings > build/port/linux64/settings.txt
```

A line is `NAME = on` or `NAME = off`, where the name is a switch, a group of
them or `all`. When two lines cover a switch, the later one decides. The
command line comes after the file:

- `--set oil-fire=off` turns one switch, `--set difficulty=off` a group.
- `--original` turns every change off, which gives the original game.
- `--settings FILE` reads another file in place of `settings.txt`.
- `--set-at 600:oil-fire=off` turns a switch at a frame of the run.

## Compare with the emulator

These need the BIN and PCSX-Redux. They have run under WSL, where the emulator
is the Windows program (`/mnt/c/.../pcsx-redux.exe`). Say where it is, build
the Developer's Cut disc, record a session of it, then let the port follow the
recording:

```sh
export PCSX_REDUX=/path/to/pcsx-redux
make build EDITION=dc
make trace EDITION=dc
make port-replay PORT_TARGET=linux64
```

`make port-replay` fails where the game's calls part from the recording's. It
also compares the RAM at each wait for the vertical blank and lists the
variables that differ, which is no failure: some differ already. Run it before
your change too, and look for names that are new in the list.

| `SESSION` | What it plays | Time to record |
|---|---|---|
| `orbonne` (default) | A new game, up to the first battle | 1 to 2 minutes |
| `new-game` | The same, through the battle to the save | 18 to 23 minutes |
| `world-map` | Continue from that save to the formation screen; record `new-game` first | 15 to 17 minutes |

Give the same `SESSION` to `make trace` and `make port-replay`. `make trace`
closes an emulator that takes more than 150 seconds for 1800 frames. On a slow
computer, give it longer with `export EMULATOR_WATCHDOG=600`.

To compare the original game instead, build and record the original disc:

```sh
make build
make trace
make port-replay ORIGINAL=1 PORT_TARGET=linux64
```

`make port-route` needs no recording. It plays a new game to its save and
continues from it to the formation screen, then compares its pictures with
those `make smoke` takes in the emulator, in up to half an hour. The title and
the first battle must be equal; for the others it prints how many pixels
differ:

```sh
make smoke EDITION=dc
make port-route PORT_TARGET=linux64
```

Without `PORT_TARGET`, both `port-` commands run the `linux32` program. They run
it in the Docker image, which has the 32-bit C library; started by hand, that
program needs the library on your system.

## On Windows

The program and its three tests, the `.exe` files of `build/port/win64` (or
`win32`), need nothing installed. Copy them and your BIN to a folder on a
Windows drive, and open Git Bash there:

```sh
./fft_memory_test.exe
./fft_twin_test.exe
mkdir test
./fft_loader_test.exe test
./fft_port.exe --stop-at-main test/loader_synthetic.bin
./fft_port.exe --tap start --stop-at open_title_update_menu --shot title.png
```

The tests end with status 0 and the two runs of the program with 4
(`echo $?`). Only the last command needs the BIN; the one before it uses the
small disc the loader's test writes.

CI runs these on Windows too, except the last, as it has no BIN. A whole
session on Windows has run only by hand, on one Windows 10 computer.
