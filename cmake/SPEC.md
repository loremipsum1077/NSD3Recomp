---
id: nsd3recomp-build
type: module-design
status: draft
title: 'Build system: locating the decomp, patching it, choosing a profile'
parent: nsd3recomp-architecture
references: [nsd3recomp-compat, nsd3recomp-patches, nsd3recomp-mods, nsd3recomp-gapfill, nsd3recomp-tools]
tags: [build, cmake]
---

# Build system

## Responsibility

`CMakeLists.txt`, `CMakePresets.json`, `cmake/` and `config/` turn two source trees (this repository
and an NSDiablo3Decomp checkout) plus the player's copy into one link: `d3_platform` (the SDK,
renderer, host and input layers), `d3_decomp` (the game, compiled for the host), `d3_replace`,
`d3_extracted`, `d3_vorbis_setups` and `d3_sound`, linked into `d3`.

Four decisions live here and nothing else does:

- **Where the decomp is** — `cmake/Decomp.cmake` resolves it in a fixed order
  (`-DD3_DECOMP_DIR`, `$D3_DECOMP_DIR`, `extern/NSDiablo3Decomp`, `../NSDiablo3Decomp`) and stops with
  a clear error rather than guessing. The decomp is never vendored into this repository.
- **How the decomp is compiled** — `cmake/DecompSources.cmake` mirrors the decomp's per-library
  settings that change behaviour and drops those that only reproduce the original bytes, applies the
  patches (`nsd3recomp-patches`), and holds patches whose text is built from a setting or a loop.
- **Which bootstrap profile the build is** — see the exclusivity rule below.
- **Which mods are built in** — the `D3_MOD_*` options, seeded from `config/mods.json` and read back at
  run time from the save folder (`nsd3recomp-mods`).

Presets exist for `macos`, `linux`, `windows`, `android-x64`, `android-arm64`, `ios-sim` and
`ios-arm64`; the desktop presets turn on Loose Files (`D3_MOD_LOOSE_FILES=1`) because the hideout and
the zone builder are built only with it.

## Bootstrap profiles are exclusive

A build takes its generated game data from exactly one route, and the routes never substitute for each
other:

- **Switch route** — generated from the copy's 2.7.7 `exefs/main` (the decomp's
  `bootstrap_game_data.py --only 2.7.7`), which is also what pins the includes to the right version.
- **Desktop v1 route** (`-DD3_NO_SWITCH=ON`) — generated from staged PS4 metadata
  (`tools/stage_desktop_metadata.py`) with the decomp's `--no-switch` bootstrap. Configure fails unless
  the decomp's manifest marks a complete desktop v1 bootstrap, and **a Switch-generated input may not be
  used to get through that gate**. The manifest's `formats` field then decides the save schema:
  `console` (the game's own protobuf schemas and saved-attribute tables, so a v1 save folder can be
  upgraded once) or `desktop-v1` (renumbered desktop schemas).

Treating these as interchangeable is the mistake this rule exists to prevent: the two produce different
attribute ids and layouts, and their saves must stay isolated.

## Boundary

- The build **reads the copy for data, sizes and shaders** (`tools/extract_data.py`,
  `tools/gen_nvn_null.py`, the shader translators) but never stores what it read in git.
- `-DD3_SIZE_HINTS=` is the documented way to build with no 2.6.2 cartridge debug file: with it empty,
  each data symbol's size comes from the distance to the next known symbol.
- Host-specific linking is deliberate and narrow: a private static C++ library on macOS so the game's
  `operator new` cannot reach Apple's frameworks (`docs/ARCHITECTURE.md`), SDL fetched from source for
  Android and iOS, `build/win-tools/` as the search path for the Windows toolchain.
- **No two instances of one build during a test**, and a per-profile save folder: see
  `nsd3recomp-host`.
