---
id: hero-siege-architecture
type: architecture-design
status: draft
title: "Hero Siege architecture: one switch over proven port machinery"
parent: hero-siege-goal
depends-on: [nsd3recomp-architecture, nsd3recomp-mods, nsd3recomp-patches]
tags: [hero-siege, architecture]
---

# Hero Siege architecture

## Drivers

- The mode is a **mod**, not a game mode the port grows: single setting, default off, and
  a build without it is byte-identical in behavior to today's port.
- The WC3 loop re-cuts almost entirely onto machinery already proven here (synthesized
  worlds, marker spawn control, vendor and loot paths, death-menu revive, XP hooks). The
  mode should be **composition**, and only its clock is genuinely new.
- The port's hard rules apply unchanged: decomp read-only, shared hooks only,
  sidecar-only save data, no new netcode (`nsd3recomp-mods`, `nsd3recomp-patches`).

## Decisions

**One switch.** `D3_MOD_HERO_SIEGE` is an entry in `config/mods.json`: one row on Options >
Mods, a CMake option, and the gate on every Hero Siege patch (`@@ when D3_MOD_HERO_SIEGE`,
`docs/PATCHES.md`). Run-shaping knobs (difficulty level, hero modes, event toggles) are
`src/mods/mod_rows.h` rows read through the same settings surface; per-hero picks are a
sidecar `<save>/hero_siege.txt` keyed by the 64-bit hero id, the `dual_class.txt` pattern.
A build without the option compiles in none of the mode's files and applies none of its
patches.

**New code lives in `src/mods/`.** One mod family (`hero_siege*.cpp` plus `.inc` files
appended into patched decomp copies where behavior must happen inside an existing game
function), with the module split below. No new top-level directory or layer.

**The clock is server-side.** The wave scheduler, event gates and run state run on the
game's server side (so the headless host can run a siege); clients see the result as
ordinary actor and spawn traffic. No new message types.

**Synthesized areas in a SNO block of its own.** Hero Siege registers its
WORLD/LEVELAREA/SCENE/MARKERSET SNOs in a reserved block separate from the hideout's
930000 block (`src/mods/hideout.cpp`), following the hideout conventions for cloning and
registering definitions, and never shares the hideout's worlds or layout files.

**Reference, never import.** The user's local copy of X-Hero Siege v3.34 and public
write-ups are cited by page/field (inventory:
`.thinkrail/context/HERO-SIEGE-map-inventory.md`). The .w3x is not a build input; nothing
is read from it at build or run time; its names never appear in the game.

**Build the wave slice first.** The one thing to build first to prove feasibility: one
synthesized castle hub + one lane + a timed wave spawn schedule + leak detection (a wave unit
reaching the hub). This exercises the only genuinely new machinery (the scheduler) against the
riskiest carried systems (spawn override, monster marching, area travel) before anything
cosmetic is attempted. **Built and proven** (`src/mods/hero_siege.cpp`, playtest mode `siege`):
the server clock spawns 5+N real monsters per wave on schedule and they engage the heroes
under ordinary monster AI, with no new message types and no behavior change when the switch
is off. Two carried assumptions moved as a result: the hub's LevelArea is **not** town-flagged
(town level areas carry no monsters or spawns; the hub's town character is mode behavior), and
wave units spawn through the direct actor-add path on the schedule clock, not through marker
spawn control (that stays reserved for the lanes' ambient streams). See `hero-siege-lanes` and
`hero-siege-waves` for the range and door-pairing limits the probe exposed.

## Module map

One responsibility each; dependency edges are recorded once, in the modules' frontmatter.

| Module | Owns | Stands on (proven here) |
|---|---|---|
| `hero-siege-heroes` | hero pick, pick persistence, hero-image duels | hero select + `PlayerGetClassUIName` surfaces; `dual_class.txt` sidecar pattern; SkillKit lookup family; `worldboss.cpp` spawn pattern; `ai_heroes.cpp` seats |
| `hero-siege-waves` | wave clock: schedule, spawn, frenzy, leak | server clock on the `D3ModServerUpdate` hook (`worldboss.cpp` precedent); direct actor-add at scheduled gate points (`cheats.cpp` spawn pattern); `spawnlike` + `SMarker` spawn control kept for lane ambient streams (`hideout.cpp`); monster teams/`ATTRIBUTE_FORCED_ENEMY_ACDID` (`cheats.cpp`) |
| `hero-siege-lanes` | castle hub, four lanes, event arenas, travel | synthesized `WorldDefinition`/`LevelAreaDefinition`/`MarkerSetDefinition`; `SGameACDChangeWorld` warps; waypoint injection (`Act.cpp.patch`) |
| `hero-siege-economy` | gold, shops, item pool, tomes | vendor/`NPCOperate` path (`pvp.cpp` Griffyth vendor); loot generation + filters + `salvage.cpp`; attribute-override injection (`zone_levels.cpp`) |
| `hero-siege-progression` | XP/level/gold gain, difficulty ladder | `Experience.cpp.patch` hooks (`D3ModExperience`, `D3ModZoneXpLevel`); `zone_levels` monster-level table; upscaling (`SPlayer.cpp.patch`) |
| `hero-siege-run-state` | run lifecycle, penalties, defeat, restart | death-menu revive API (`ai_heroes.cpp` declarations); `RESURRECTION_DELAY` flags (`cheats.cpp`); run-end precedent `rift_close.cpp` |
| `hero-siege-credit` | kill attribution, counters, reward grants | death-event hook (`D3ModPvpOnKill` precedent, `SGameStats.cpp.patch`); `stats.cpp` counters |

## Boundary

| Allowed | Not allowed |
|---|---|
| New files under `src/mods/` gated by the switch | Editing the decomp checkout |
| Patches carrying `@@ when D3_MOD_HERO_SIEGE`; new shared-hook declarations in `hooks.cpp` | Two mods patching the same decomp line |
| Reuse of class/skill/item/monster/vendor/loot/revive systems | New classes, new art pipeline, new asset formats |
| Synthesized SNOs in the Hero Siege reserved block | Overlapping the hideout's 930000 block or its files |
| Server-side scheduler inside existing game tick/actor traffic | New netcode, new message types, >4 seats |
| Sidecar text beside the save (`hero_siege.txt`, schedule/shop files) | New hero save bytes |
| The game's own UI wording for everything shown | WC3 unit/hero/item names in the UI |

## Feasibility verdict per borrowed mechanic

Confirmed map evidence per row: the extracted inventory
(`.thinkrail/context/HERO-SIEGE-map-inventory.md`) or the cited public page.

| WC3 mechanic | Carried by | Verdict |
|---|---|---|
| Hero pick at obelisks | hero select, `PlayerGetClassUIName`, gizmo `NPCOperate`/operate pattern | **Carries** — a new pick surface on existing systems |
| Named hero roster with bespoke ability kits | 6 D3 classes + SkillKit/dual-class + Skills menu | **Carries in kind** — 8→6 roster collapse; kits are curated existing powers; per-hero curation is design work |
| Timed waves from 4 directions, rotating | server clock (`D3ModServerUpdate` hook) + direct actor-add at gate points | **Carries** — proven by the wave slice (`src/mods/hero_siege.cpp`): four waves of 5+N units fired on schedule; rotation across lanes still to build |
| Wave bosses with stats set | monster spawn + attribute override (`zone_levels` pattern) | **Carries** — slice used a stronger monster type as the boss stand-in; stat ladder untried |
| Creeps marching the lanes; targeting the heroes/castle | monster brain + per-actor threat list (`ThreatListEntry`, `BrainAPIActorGetHighestThreatTarget`), team 10 (`TEAM_MONSTER_0`), forced-enemy attribute | **Carries with range limits** — monsters engage only inside the engine's monster activation range (far spawns stay dormant and despawn), and scene copies have no monster-crossable door pairing, so gates must sit within activation reach of the defense line; long lane marches need the door-pairing problem solved first |
| Castle + attack towers that shoot creeps | nothing — D3 gizmos are not HP-bearing attackable structures with weapons | **Nothing to stand on** — the wave slice probes the stand-in (a defender monster group on the players' team, or a gizmos-only castle); decision deferred to that probe |
| Hero death penalty + timed revive | death-menu revive, `RESURRECTION_DELAY`, game gold for the fine | **Carries** |
| Shops at lane junctions | vendor path (Griffyth precedent), game item pool | **Carries** |
| Kills → gold and XP | `Experience` hooks, loot pipeline, `AddGold` pattern | **Carries** |
| Kill-count/clock gated event arenas | `worldboss.cpp` spawn pattern, `stats.cpp` counters | **Carries** |
| Hero-image duel (4× copy of your hero, no powers) | worldboss-style spawn; hero-model monster actors unproven | **Needs work** — probe: spawn a class-model actor on a hostile team with attribute overrides |
| Dual heroes (hot-swapping pair) | nothing — no proven in-place ACD swap | **Nothing to stand on** — deferred |
| Stat tomes / `-buy tomes` cash-out | attribute overrides + sidecar persistence | **Carries**, new binding |
| Extreme ladder 1–999 | `zone_levels` table + `D3ModExperience` multiplier + upscaling | **Carries** |
| All-players defeat / victory end | game's own end paths; `rift_close.cpp` conductor rewrite precedent | **Carries** |

## Invariants

- Switch off ⇒ identical port behavior; every Hero Siege patch and hook call is gated.
- The party stays four-wide; AI-hero seats are the only seat filler.
- Siege state is single-source server-side; clients learn it through existing traffic.
- Hero Siege SNOs live only in its reserved block; the hideout ranges are untouched.
- Saved-data format of heroes is unchanged: everything siege-specific is sidecar text.
- WC3 content stays a citation: no map bytes, names or numbers shipped.

## Out of scope

- 8-player games and WC3 player slots; PvP between siege players.
- Run-to-run persistent siege meta (seasons, ranks).
- Faithful wave tables and shop prices; WC3 terrain or models.
- Dual-hero swapping (deferred; no carrier yet).
