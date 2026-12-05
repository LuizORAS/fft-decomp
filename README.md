# Final Fantasy Tactics decompilation

[![check](https://github.com/LuizORAS/fft-decomp/actions/workflows/check.yml/badge.svg)](https://github.com/LuizORAS/fft-decomp/actions/workflows/check.yml)

> Status: 100% decompiled; the rebuilt disc matches the original byte for byte ✅

A matching decompilation of the North American PlayStation release of *Final
Fantasy Tactics* (`SCUS-94221`, [redump](http://redump.org/disc/55/)). Every
game function is C that compiles to the original bytes, except the routines
the original programmers wrote in assembly, which are `.s` files that
assemble to them. The Sony libraries the game links are reconstructed the
same way. `make build` links every module whole and writes a disc that is
identical to the original.

Game files and proprietary Sony tools are not included: the build reads the
game's data from your own copy of the disc.

## Where it is going

The build without options will always produce the original disc. On top of
it, the same source is meant to build:

- **Developer's Cut:** the PlayStation game with its bugs fixed, released as
  a patch for your own disc;
- **Enhanced Edition:** native ports of the same game for other platforms;
- **mods**, kept in this repository.

## Milestones

- **Build 1** (tag `build-1`): names for what was unnamed, real types for
  data, and ordinary C in place of leftover `goto`s and register pins.
- **Build 2** (tag `build-2`): a map of the codebase.
  [`CODEBASE.md`](CODEBASE.md) explains the architecture,
  [`docs/`](docs/README.md) explains each game mechanic and where to change
  it, and `make map` generates an Obsidian vault with a page for every
  function, type and global. Every function has a summary.
- **Build 2.5** (tag `build-2.5`): the shiftable build. `make build` links
  each module whole, and every word that holds an address or a disc sector
  follows what it names, while the disc still comes out byte for byte;
  `make build SHIFT=16` and `make smoke` prove it on a disc where everything
  moves.
- **Build 3.0** (tag `build-3.0`): a repository of its own, with the whole
  history, the MIT license, credits to the original decompilation and a
  protected `main` that takes changes by pull request with CI green.
- **Build 3.1a** (tag `build-3.1a`): the Developer's Cut can be built. The
  same source makes a second disc: a change lives behind an option, a guard
  proves that nothing else changed, the code after a function that grows
  moves with everything that points to it, `make scenario` shows a change on
  both discs and `make patch` writes the release. One fix went through the
  whole path: unloading the playing music now clears its state.
- **Build 3.1b** (tag `build-3.1b`): the Developer's Cut fixes 18 retail
  bugs that write memory they do not own, read through a pointer never set
  or lose memory, among them the effect chains and records, the SP2 buffer,
  the menu arenas and heap tags, the music, color rotation and unit graphics
  slots, the effect message queue, memory card transfers cut short, the item
  sorts and the number fields. `make scenario` shows each fix on both discs,
  calling game functions directly where no retail route reaches the bug.
- **Build 3.1c** (tag `build-3.1c`): the Developer's Cut fixes 30 retail bugs
  of gameplay and AI: what the AI estimates, reaches and chooses, formulas and
  rules (Oil and fire, the Degenerator, the Healing Staff, Half of MP),
  displays, a random enemy's armor, the errands' odds and pay, the unit list,
  a restarted movie and the item sorts. Four more that the plan listed stay as
  retail has them: three change nothing in the game and one would take the
  variety of random enemy equipment. An audit checked the claims behind every
  block, and `QUIRKS.md` says what War of the Lions (PSP) does with most of
  them.
- **Build 3.1d** (tag `build-3.1d`): the Developer's Cut makes its first
  improvements and its first edits of game data. The name "Music" opens the
  Music Test, whose 96 titles now read in English; the four book treasures
  open the four Japanese sound novels the disc held unused; Oil doubles a
  fire weapon's damage as it does a fire ability's; and two water abilities
  get their names, and one its help, right. Two leftover bugs are fixed: the
  EQUIP item sort and the AI's Monster Skill height test. An inventory of
  what the disc holds unused came before the improvements; the rest of it
  stays as retail, since restoring it would take design of our own, and so
  do two rules measured and left alone. A blind reviewer audited the claims
  at the end of each phase of work.
- **Build 3.1e** (tag `build-3.1e`): code debt that changes no byte of either
  disc. EQUIP's and BUNIT's unit records embed the battle menu's status
  record; four addresses with a second name read through the tables that own
  them; the seven AI bytes of an ENTD record are one union; the portrait-flip
  toggle and four staged-status routines, which BATTLE and WORLD each carry,
  compile from one text, and three WORLD routines from their twin's; and the
  stale "Type debt" comments go. A blind reviewer audited the claims and
  found no code wrong and five texts to sharpen.

## Getting started

Requirements:
- Docker (the engine alone is enough);
- the `SCUS-94221` BIN at `./scus-94221.bin` (optional: `make check` and
  `make build` check every function against its hash without it).

Then run:

```sh
# Prepare environment
make bootstrap

# Then use one of the following (make help for more):
make check     # verify all code against checksums (without BIN)
make build     # link every module and a byte-matching disc (the disc needs the BIN)
```

`make build` writes `build/disc/output-scus-94221.bin` and `.cue`.

## The Developer's Cut

The same source builds the Developer's Cut, which changes retail behavior
(bug fixes first) behind the options of
[`target/editions.yaml`](target/editions.yaml), while the build without an
edition stays the original disc:

```sh
make build EDITION=dc   # its disc in build/dc/disc (needs the BIN)
make patch EDITION=dc   # its xdelta3 patch from your BIN, in build/dc/release
```

`make patch` writes `scus-94221-dc.xdelta`, a cue sheet for the patched image
and a `README.txt` with both discs' size and SHA-256 and how to apply the
patch (Delta Patcher, Rom Patcher JS or `xdelta3`). The changes it holds are
the [`QUIRKS.md`](QUIRKS.md) entries marked "Fixed under"; `make map`'s
Build 3 backlog page counts them. [`AGENTS.md`](AGENTS.md) ("Changes under
an option") has the rules for adding one.

## Documentation

- [`CODEBASE.md`](CODEBASE.md): how the game fits together and where to find
  things.
- [`docs/`](docs/README.md): one page per game mechanic, and guides for
  common changes.
- [`AGENTS.md`](AGENTS.md): the working rules (layout, names, types,
  matching) and every `make` command.
- [`QUIRKS.md`](QUIRKS.md): retail bugs and code that looks wrong on purpose.

## Credits

- **Original source:** [adamrt/fft_decomp](https://github.com/adamrt/fft_decomp)
  by Adam Patterson ([@adamrt](https://github.com/adamrt)), the decompilation
  this project started from. Its history is kept here, and he gave the
  go-ahead to build on it. 🙏⚔️✨
- **[FFHacktics](https://ffhacktics.com/wiki/):** this project is an ode to
  its community. ❤️

## License

The source code, tools and documentation are released under the
[MIT License](LICENSE).
