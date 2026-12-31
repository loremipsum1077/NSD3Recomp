---
id: hero-siege-heroes
type: module-design
status: draft
title: Hero selection and hero-vs-hero identity
parent: hero-siege-architecture
depends-on: [nsd3recomp-mods]
tags: [hero-siege]
---

## Responsibility

Owns the hero side of a siege run: the pick (an obelisk-style selection in the castle hub
from the player's own classes), keeping that pick across respawns and rejoins, and the
hero-vs-hero identity that image duels fight against.

## Contract

- The roster is the player's copy's playable classes; a pick is a class choice, shown with
  the game's own class wording (`PlayerGetClassUIName` precedent, `nsd3recomp-mods`).
- The pick is made at an operable gizmo in the hub (the hideout `kExitActor`/operate
  pattern) and recorded in `<save>/hero_siege.txt` keyed by the 64-bit hero id — the
  `dual_class.txt` pattern (`src/mods/dual_class_save.h`).
- An image duel spawns a hostile actor wearing the hero's own class model with scaled
  attributes and no player powers, using the `worldboss.cpp` pattern (encounter lookup,
  good spawn location, warp to it).
- Seats below four humans are filled by the AI-heroes mod (`src/mods/ai_heroes.cpp`),
  never by a new bot.

## Boundary

- **Allowed:** the SkillKit lookup family and trait slots (dual-class precedent), actor
  attribute overrides, patched hero-select/party screens gated with
  `@@ when D3_MOD_HERO_SIEGE`, new shared-hook declarations.
- **Not allowed:** new classes, new hero models or art, new hero save bytes, new message
  types, player-vs-player duels (images are AI actors), WC3 hero names in the UI.

## Invariants

- Every joined player has exactly one hero actor; a respawn returns the same hero with the
  same pick.
- Hero Siege never changes hero identity for non-siege game types.
- A save with sidecar picks still loads in an unmodded build (hero bytes stay vanilla).

## Borrowed

- Obelisk selection: user's local copy, `war3map.j` hero-chooser units spawned at the
  Hero_Obelisk / Summoner / Mino / Ice_Lord / Axe / Hoa_Nam / Saber rects and walking to
  the `Center_Hero_Select` area. **Unconfirmed:** the pick interaction itself (unit click
  vs dialog) — probe: `Dialog` and `Button_1_Check` trigger bodies.
- Pick economy: map strings `STRING 953` — `-random` (random hero, +4,000 gold) and
  `-repick` (5,000 gold, ankh of reincarnation, game level 1 only); re-cut as pick knobs,
  chat commands are not ported.
- Hero Image duel (copy with 4× stats, no abilities) and the all-image fight (8 copies at
  2× stats): `STRING 950`. Rewards re-cut (+100 to all attributes; a spell-immunity item).
- Dual Heroes mode (`STRING 962`): confirmed in the map, **deferred** — no proven in-place
  actor swap in the port (see `hero-siege-architecture`).

## Acceptance probes

- build without the switch, launch → hero select, party and saves behave as today.
- switch on, pick a class, die, revive → the same hero returns at the hub with its pick.
- delete `<save>/hero_siege.txt` mid-run → the run asks for the pick again; nothing else
  about the save changes.
- start an image duel → a hostile class-model actor fights the players and uses no player
  powers; no extra player ACD appears.
