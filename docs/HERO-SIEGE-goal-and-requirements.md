---
id: hero-siege-goal
type: goal-and-requirements
status: draft
title: "Hero Siege: WC3 castle-defense recreated with Diablo III heroes"
parent: nsd3recomp-goal
tags: [hero-siege, goal, scope]
---

## Goal

**Hero Siege** is an opt-in play mode: up to four heroes defend a castle against timed
waves of monsters arriving from four lanes, grow stronger from the kills, buy items with
the gold those kills pay, and clear boss encounters gated behind kill counts and clocks —
until the final wave is beaten or the castle falls. It is a recreation of the Warcraft III
custom map **X-Hero Siege v3.34** (Sogat ft Mup; Castle Defense, 96×224, playable 96×222,
recommended 4–8 players) rebuilt entirely from systems the player's own Diablo III copy
already has — classes, skills, monsters, items, gold, vendors, loot.

The mode's founding claim, which the graph exists to prove or break: *most of Hero Siege
already exists in Diablo III in similar form.* The per-mechanic verdict — which existing
port system carries it, and which has nothing to stand on — is recorded once in
`hero-siege-architecture`.

## Audience

Players of the port who want an objective-based co-op loop outside the campaign and rift
rotation, with their own hero and familiar controls, filled out by the AI-heroes mod when
fewer than four humans join.

## Capabilities

- **Hero selection** from the player's own class roster, per run, kept across respawns;
  hero-vs-hero identity for image duels (`hero-siege-heroes`).
- **A wave engine**: timed creep waves spawning at lane gates, rotating direction, escalating
  on a run clock; wave bosses; frenzy events; leak detection (`hero-siege-waves`).
- **A siege map** of synthesized areas — castle hub, four lanes, event arenas — joined by
  waypoints and portal warps, never a seamless overland (`hero-siege-lanes`).
- **An in-run economy**: gold from kills, lane-junction shops, curated item pool, boss drops,
  stat-tome cash-out (`hero-siege-economy`).
- **Progression on the run clock**: XP and gold from kills, a monster difficulty ladder,
  a hero level cap (`hero-siege-progression`).
- **A run lifecycle**: pick gate, special-event windows, death penalty and respawn, defeat
  of all players, restart (`hero-siege-run-state`).
- **Kill credit and rewards** riding the port's existing kill-attribution, stats and loot
  paths (`hero-siege-credit`).

## What the mode is not

- **Not a Warcraft III port.** Map data, terrain, art, unit names and numbers are reference
  only. Heroes are D3 classes, creeps are D3 monsters, items are D3 items from the player's
  copy; nothing from the .w3x archive is imported into this GPL-3 repository, and no name
  from the map is shown to the player.
- **Not the 4–8 player map.** The WC3 4–8 assumption is pruned to the port's four-wide
  party (local co-op, LAN co-op, self-host, headless host, AI-hero seats). No new netcode,
  no new message types.
- **Not new content plumbing.** No new class, no new art pipeline or asset format, no new
  loot system, no new hero save bytes (per-hero choices live in sidecar text beside the
  save), no seamless overland.

## Requirements

- One setting gates everything: `D3_MOD_HERO_SIEGE`, off by default; a build or a menu
  without it behaves exactly as the port behaves today.
- Every mechanic stands on a proven port system or is called out as a gap with the probe
  that closes it (`hero-siege-architecture`).
- Anything about the map's rules not read from the map copy itself or a cited source is
  marked *unconfirmed* in the module that owns it, with the probe that would confirm it.

## Non-goals

- WC3-faithful numbers (per-wave HP and gold tables, WC3 shop prices), a WC3-shaped hero
  roster, WC3 terrain or art.
- Eight-player sessions, player-vs-player inside the siege (image duels are AI actors),
  run-to-run persistent siege meta.
- A standalone map format or any build-time reading of the .w3x file.
