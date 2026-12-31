---
id: hero-siege-lanes
type: module-design
status: draft
title: Castle hub, four lanes and event arenas
parent: hero-siege-architecture
references: [hero-siege-waves, hero-siege-economy]
tags: [hero-siege]
---

## Responsibility

Owns the mode's geography: the castle hub (town-flagged synthesized area), the four lanes,
the event arenas, each lane's spawn gate and castle-side leak zone, and the warp/waypoint
network between areas.

## Contract

- Definitions are synthesized the way the hideout synthesizes them: clone a game
  `WorldDefinition`/`LevelAreaDefinition`/`MarkerSetDefinition` and write the changed
  fields, name the level area so the act reads off the name, build lane marker sets with a
  `spawnlike` source level area so spawns resolve inside the lane
  (`snoLevelAreaOverrideForSpawns`). The hub's level area is a copy of the game's hub with
  its town flags **off**: a town level area over dungeon tiles is what the game's spawn
  search refuses, and the hub's town character (checkpoint, shops, respawn) is mode
  behavior, not a definition flag. The world keeps the game's
  `WDF_TREAT_AS_ONE_SCENE`/non-uniform-scene-size flags — without them nothing spawns in
  the synthesized world.
- A synthesized world's entrance exists only if a scene-attached marker set holds a start
  marker whose actor has a `PORTAL_DESTINATION`-type gizmo (e.g. `Start_Location_Team_0`);
  dungeon-portal actors add minimap portals and proximity interaction, not entrance
  registrations. Entering it runs the engine's keep-all-active recipe per scene
  (`SPlayerMarkSceneAsEntered` + `SceneCommonDataActivate` +
  `InactiveMarkerActivateAllInScene`) — without it scenes and their monsters stay dormant.
  Gate, leak, start and door points are snapped to the nearest walkable ground cell of the
  source scene definition: a hand-picked point may hold no ground, and an ungrounded start
  lands the party wherever the engine finds the nearest real one.
- Registration is via the SNO TOC (`SNOFileAddEntry` pattern) in the Hero Siege reserved
  block (`hero-siege-architecture`); definitions are served as loose files like the
  hideout's, in the mode's own folder beside the save.
- Travel is warp-only: `SGameACDChangeWorld` for area changes (dragging local co-op
  mates), injected waypoint entries for fast return, portal gizmos using the game's own
  dungeon-portal actor for hub↔lane movement.
- Within the hub and within one lane, tiles are continuous (scene clusters, join/align
  conventions); across areas, only warps.

## Boundary

- Must not reuse, modify or overlap the hideout's worlds, its layout files, or its 930000
  SNO block.
- No seamless overland: areas join only through the warp path above.
- Known limit (wave slice): scene copies carry no door pairings a monster brain can cross,
  so wave units do not walk across synthesized tile boundaries yet — a lane is provably a
  single walkable strip whose gate sits within the engine's monster activation range of the
  defense line. Cross-tile marching needs the scene-copy door pairing solved.
- Geometry numbers are this mode's design; WC3 terrain dimensions are reference only.
- Art is re-cut from the copy's existing scene/prop/monster pools; no new asset formats.

## Invariants

- Every lane has exactly one spawn gate and one leak zone at the hub end.
- Event arenas are reachable only through mode-gated travel; the kill-count/clock gate
  itself belongs to `hero-siege-run-state`.
- The hub is the checkpoint, shop row anchor and respawn anchor for every lane.

## Borrowed

- Overall shape — castle centered, four roads from the cardinal edges, playable 96×222
  inside a 96×224 map (epicwar page 203437): re-cut at D3 scale, not surveyed.
- Lane and arena structure: `war3map.j` rects — `Nextwave_*` gates per side, the castle
  arena and hero arena, four race army staging rects, the Muradin event rect, a circle of
  power south-east of the castle (`STRING 950`).
- **Unconfirmed:** lane forks and where the four shops sit (a 2.22-era guide says shops at
  the four main-road junctions). Probe: enumerate `gg_rct_*` rects and `Trig_Shop_*` bodies
  in `war3map.j`.

## Acceptance probes

- launch a siege run → hub + four lanes load; the waypoint map lists them **only inside
  siege runs**; a switch-off build shows the ordinary waypoint set.
- hub↔lane portal round trip works for a full local four-player party.
- two sieges with different zone files in the same save folder do not collide and do not
  touch `hideout/`.
