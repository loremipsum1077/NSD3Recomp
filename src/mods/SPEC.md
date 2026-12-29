---
id: nsd3recomp-mods
type: module-design
status: draft
title: 'Mods: what players switch on, and where it hooks in'
parent: nsd3recomp-architecture
depends-on: [nsd3recomp-patches]
references: [nsd3recomp-build, nsd3recomp-gfx]
tags: [mods]
---

# Mods

## Responsibility

Everything that changes how the game plays or looks, as the player chooses it. One setting list drives
the whole area: `config/mods.json` names each mod (`D3_MOD_*` id, title, group, choices, default, a
validation pattern), which is what the game's Options > Mods menu renders, what CMake turns into build
options, and what the player's `<save>/mods.txt` stores. `src/host/mod_settings.cpp` seeds the values
from the build's option defaults; the menu changes them from there.

Implementation splits in two, and the split is the boundary:

- **`src/mods/`** — new code: features with no equivalent in the original (hideout and its zone
  builder, challenge rift recorder, camera modes, filters, AI heroes, classless play, language packs,
  controller prompts, enchanting reworks, events, loot filters).
- **`patches/`** — edits to a *copy* of a decomp file at build time, for behaviour that has to happen
  inside an existing game function. `docs/PATCHES.md` (`nsd3recomp-patches`) owns the kinds and the
  format.

## Boundary

- **Mods hook through shared hook points, never by stealing a line.** Two mods cannot both replace the
  same line of a decomp file, so the places several mods need are patched once (`cmake/DecompSources.cmake`,
  "shared hooks") to call the declarations in `src/mods/hooks.cpp`, and each mod that is on is called
  in turn. CMake defines `D3_HOOK_<MOD>=1` for the mods that use them. A new mod that needs an
  existing hook adds a declaration there instead of writing its own patch over the same code.
- **A mod may not rewrite the game's files in the decomp.** The decomp checkout stays identical to the
  original game; every change is a patch or a file in this repository.
- **Picture-only mods stay out of the renderers.** Higher resolution, filters, FSR/RCAS and MSAA are
  mods that ask `src/gfx` for a bigger surface or a post pass; the renderers themselves do not decide
  to offer them (`nsd3recomp-gfx`).
- **Mods that change saved data must say so.** Enchanting reworks and extra sockets are dropped by the
  unmodded game when it saves, so a build with them on warns the player to keep a copy of their saves.

## Decisions

- Mods are chosen **in the game's own menu**, not in an external manager or a config the player has to
  find on disk. That is why the setting list is data (`config/mods.json`) shared by the game UI, the
  build and the settings file.
- Some mods are **on by default** because the port would otherwise look like a downscaled console build
  (higher resolution and picture defaults, exit-game, name entry, the online server menu); a default is
  a build-time option (`-DD3_MOD_<NAME>=OFF`) rather than a player-visible switch they must remember.
