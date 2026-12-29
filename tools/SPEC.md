---
id: nsd3recomp-tools
type: module-design
status: draft
title: 'Tools: setup, shader translation, data extraction, measurement'
parent: nsd3recomp-architecture
references: [nsd3recomp-build, nsd3recomp-shaders, nsd3recomp-gapfill]
tags: [tools, python]
---

# Tools

## Responsibility

The programs that make a build possible and tell us whether it works. Four jobs:

- **Setup and play front ends.** `installer.py` (the page behind `Diablo III.bat`/`.command`/`.sh`:
  tools check, game folder, decomp checkout, game data, build, shader setup) and `mods.py` (the Mods
  page). `release.py` and `tools/release/` make the release archives, which carry the source and every
  tool but never game files or a built game. `nup.py` unpacks a `.nup` container — base game plus its
  updates overlaid in version order, language packs read but never decrypted.
- **Turning the copy into build inputs.** `extract_data.py` (the 286 undeclared data symbols, see
  `nsd3recomp-gapfill`), `extract_vorbis_setups.py`, `gen_nvn_null.py`, `stage_desktop_metadata.py`
  (the PS4 route's metadata staging), `tools/ps4/` (`ps4game.py` links a PS4 copy into a game root,
  `ps4pack.py` converts a PS4 copy's data for a no-Switch build).
- **Shader translation.** `switch_shaders.py`, `ps4shader/`, `shader_translate.py`, `touch_shaders.py`,
  `fsr3_shaders.py`, `tools/shader_check/`. Their design record is `nsd3recomp-shaders`.
- **Measurement and regression.** `compile_probe.py` (how many decomp files the host compiler accepts,
  and the common reasons for the rest), `link_probe.py` (what is still missing at link time),
  `tools/replay/`, `tools/smoothness/`, `tools/showcase/`, the play and campaign scripts, and the
  `test_*.cpp` / `test_*.py` standalone regressions that run without game data or a decomp checkout.

## Boundary

- **Tools never decrypt and never ask for a key.** They read files that are already readable. The one
  exception allowed in the PS4 route is reading the player's own copy for a table by SHA-256
  (`stage_desktop_metadata.py`), which hashes a table out of `eboot.bin` rather than opening the
  executable as code.
- **Anything a tool generates stays out of git** — the extracted data objects, generated NVN defaults,
  translated shader caches, staged metadata, the `.venv`/`build/win-tools` toolchains. A clean checkout
  plus the player's copy is the whole input.
- **Python tools use the standard library**; `numpy` is the only listed dependency (for
  `tools/ps4/ps4pack.py`), and heavier tools (Unicorn for the 1.0 arena porter) live in their own
  private environment rather than in `requirements.txt`.
- A standalone C++ test is a `tools/test_*.cpp` built by the tool-tests matrix, not a file in `src/`:
  source-only regressions must run with no game data and no decomp checkout.

## Decision

Progress in this port is measured, not estimated, and these tools are the record: `compile_probe.py`
and `link_probe.py` exist so "how far is the port" is a number with reasons attached, and the
source-only test matrix exists so a regression is caught before it needs a game copy and an hour of
setup.
