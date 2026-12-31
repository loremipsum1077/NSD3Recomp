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
- Wave groups spawn through the lanes' synthesized marker sets: the `spawnlike` →
  `snoLevelAreaOverrideForSpawns` mechanism plus marker spawn control
  (`D3ModZoneSpawn`, `D3ModZoneDensity`, `D3ModZoneSkips`).
- Wave units are ordinary monster actors on a hostile team (the `cheats.cpp` team-15/16
  monster-vs-everyone precedent) with attribute overrides from the difficulty ladder
  (`hero-siege-progression`).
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

- Four lanes and the rotation: `war3map.j` — `Golden_Creep_Spawn_{L,R,U,D}_{1..4}` trigger
  families, `Nextwave_{Trai,Tren,Phai,Duoi}` spawn rects, "a huge darkness wave attacks
  from WEST/NORTH/EAST/SOUTH" warnings, `Next Wave:` timer dialog, "Final wave in 60
  seconds" countdown.
- Wave bosses: `Next1`…`Next8` — spawn a level-10 hero, stats set to 200/200/200, ordered
  to attack the castle arena (confirmed body).
- Frenzy: `Golden_Creep_Spawn_*` turns random defenders' targets into gold-bloodlust
  units added to a frenzy group ordered at the castle arena; message "Creeps Frenzy !!!".
- Leak rule: `Leak_1` — a boss entering the castle area, 75 s + 30 s delay, then four race
  army groups all attack the castle arena.
- **Unconfirmed:** per-wave composition, spawn interval, creep level ramp, and the number
  of waves — 2.26-era guides describe a countdown bar, 12 special attacks, dragons at each
  level-up; those numbers are version-specific. Probe: enumerate the wave-timer trigger
  bodies and their time/unit-count constants in `war3map.j`.

## Acceptance probes

- a 2-wave `waves.txt` on the east lane → actors spawn at the east gate on schedule and
  move toward the hub without script driving them.
- a wave unit reaching the hub side triggers the leak response within the scheduled delay.
- the same schedule file on headless host and client builds produces identical wave times.
- density knob scales wave sizes only inside siege runs; a switch-off build spawns monsters
  exactly as today.
