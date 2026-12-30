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
  builder, challenge rift recorder, camera modes, filters, AI heroes, classless play, dual class, language packs,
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
- A mod that gives a hero **extra skills rides the game's own lookups** rather than building a skill
  system: the skill kit's entry lookups, the cost table and the Skills menu are patched once for
  classless play and a later skill mod joins that family (`patches/X/Common/Definitions/SkillKitDefinition.cpp.patch`,
  `patches/X/Client/UserInterface/Console/UISkillsConsole.cpp.patch`, `patches/X/Server/Powers/Powers.cpp.patch`).
  Dual class does this for one hero's chosen second class, and the two mods can both be on: for a hero
  with a pairing, its own pairing answers before the classless answer.
- Extra skills come with **no extra resource**. A second class's costs are scaled into the hero's own
  resource pool, capped so no scaled cost exceeds three quarters of that pool, and its generators do not
  refill it: the hero's own resource economy is what a pairing plays against.
- A pairing brings **no extra passive slot**. The game's four passive slots hold both classes' passives,
  and the mod reads the hero's equipped slots to know which passive the player chose — the equipped one
  *is* the pick, so the game's own trait switch (`CMSG_TRY_ASSIGN_TRAITS`) stays the only way to equip
  one, and the mod only puts back a passive the game's own save left out.
- **A mod's per-hero choice is a sidecar file next to the save, not new save bytes.** Dual class stores
  its picks in `<save>/dual_class.txt` keyed by the 64-bit hero id (`src/mods/dual_class_save.h`), which is
  the same id the hero select and profile screens carry (`digest().hero_id().id_low()`) and not the save
  file's name. The game's hero bytes stay vanilla, so an unmodded game reads the same save (see the
  boundary rule on saved data above).
- Where a mod names something to the player it uses **the game's own wording**: the pairing is shown with
  `PlayerGetClassUIName` on the main menu's game row, the hero select list and the hero profile card, and
  a second class's passive is tagged with its class name on the passive page. No invented labels, no new
  windows, and nothing that would need a translation the game does not already have.
