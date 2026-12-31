---
id: hero-siege-waves
type: module-design
status: draft
title: "Creep waves: schedule, spawn, frenzy and leak"
parent: hero-siege-architecture
depends-on: [hero-siege-lanes]
references: [hero-siege-credit, hero-siege-run-state]
tags: [hero-siege]
---

## Responsibility

Owns the siege clock: the wave schedule (composition, lane, interval, escalation), spawning
wave groups at the lane gates, wave bosses, frenzy events, and leak detection (a wave unit
reaching the castle side of a lane).

## Contract

- The schedule is a text file beside the save (`<save>/hero_siege/waves.txt`), following
  the zone-text pattern of `hideout.cpp` (`ZonesFolder`/`ReadZone`), read server-side.
- Wave groups spawn on the scheduler's own clock through the direct actor-add path
  (`GBAddWithEncounterAddStruct`, the `cheats.cpp` spawn precedent) at the lane gate's
  snapped ground point. Marker spawn control (`D3ModZoneSpawn`, `D3ModZoneDensity`,
  `D3ModZoneSkips`) and the `spawnlike` → `snoLevelAreaOverrideForSpawns` mechanism are
  kept for the lanes' ambient creep streams, not for scheduled waves: a wave needs an
  exact count, composition and moment, and the engine's spawn search only accepts
  positions on live navmesh ground.
- Wave units are ordinary monster actors on a monster team (`TEAM_MONSTER_0`, the game's
  own hostile-to-heroes team) with `ATTRIBUTE_FORCED_ENEMY_ACDID` aimed at a hero, plus
  attribute overrides from the difficulty ladder (`hero-siege-progression`). The brain
  engages only within the engine's monster activation range: units spawned farther out
  stay dormant and despawn — so gates must sit within activation reach of what they
  attack (proven by the wave slice: units closed from ~95 to ~5 units on their own).
- Countdown and warnings use the game's own HUD text via string overrides
  (`D3ModString(SNO, …)` hook family), not new UI.

## Boundary

- The scheduler decides *what spawns where and when*; it never drives actors — the monster
  brain (threat list, target styles) and navigation decide approach and targeting.
- No new message types: waves reach clients as ordinary actor traffic.
- Spawn control applies only in siege game types; global spawn behavior is untouched.
- Frenzy events mutate existing wave units; they do not create a parallel creep class.

## Invariants

- A wave belongs to exactly one lane; lane order rotates clockwise from the first lane.
- The schedule is deterministic from the run start, so host and clients agree without
  negotiating it.
- Wave difficulty rises on the run clock, never from player rank or loot.

## Borrowed

Confirmed from the map script (`war3map.j` dynamic-trigger engine), inventory §3:

- **Exactly twelve waves.** A "Next Wave:" countdown of 240 s runs between waves;
  on expiry, wave *N* spawns 5 + N hostile units of that wave's type at each of four
  gate rects (`Nextwave_*` family), attack-ordered at the castle arena, then the
  countdown re-arms; the wave counter ending at 12 stops the cycle. The wave type
  escalates through a twelve-entry standard-WC3 creep table (one type per wave).
- **Direction rotation by wave number:** wave 1 attacks from west, 2 north, 3 east,
  4 south, recurring — the "huge darkness wave attacks from …" warnings branch on
  the wave counter.
- **Wave reward:** every living, in-play hero (all eight seats) receives a temporary
  speed-bonus item each wave, skipped if already flagged.
- **Continuous lane streams:** eight lane spawn rects respawn on 15/14/13/12 s timers
  (faster as the map's game level rises), each cycle spawning three successive unit
  types from a twenty-entry race-cycle table (five undead, five orc, five night-elf,
  five human), groups of 3–4 units, all attack-ordered at the castle.
- **Boss cycle:** every 75→60 s (faster with game level), four boss hero types
  (`Uear`/`Othr`/`Ekgg`/`Hlgr`) rotate through the eight lane rects; each boss's
  three primary stats are *set* to a per-lane multiplier × (25 + 25 × difficulty
  level), its level is 2/4/7, and it is granted up to three custom abilities from a
  twelve-ability table. The `Next1`…`Next8` leak-boss spawns sit in the same family.
- **Dragon attacks:** on the level-escalation timers, a dragon group spawns from two
  rects and attacks the castle.
- **Frenzy (`-buy tomes`):** a one-shot purchase arms `Golden_On`, after which
  `Golden_Creep_Spawn_{L,R,U,D}_{1..4}` periodic triggers (40 s each, four lanes ×
  four spawn points) keep adding gold-bloodlust creeps owned by the frenzy player
  and ordered at the castle arena; message "Creeps Frenzy !!!".
- **Leak rule:** `Leak_1` — a boss entering the castle area, 75 s + 30 s delay, then four
  race army groups all attack the castle arena.
- **Kill gold is never redistributed by script** — the map relies on per-unit WC3
  bounties, so the last hitter keeps it.

What 2.26-era guides add (6-minute gaps, "12 special attacks") describes a different
variant family; where a write-up and the map copy disagree, the copy governs the
borrowed shape.

## Acceptance probes

- a 2-wave `waves.txt` on one lane → actors spawn at its gate on schedule and engage the
  defense without script driving them (proven for a single castle-gate lane by the wave
  slice, playtest mode `siege`).
- a wave unit reaching the hub side triggers the leak response within the scheduled delay.
- the same schedule file on headless host and client builds produces identical wave times.
- density knob scales wave sizes only inside siege runs; a switch-off build spawns monsters
  exactly as today.
