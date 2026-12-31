---
id: hero-siege-credit
type: module-design
status: draft
title: Kill credit and rewards on existing loot paths
parent: hero-siege-architecture
references: [hero-siege-economy, hero-siege-progression]
tags: [hero-siege]
---

## Responsibility

Owns attribution: who killed what, the run's kill counters, and granting kill rewards onto
the paths that already hand out XP, gold and loot. Feed the event gates with counters.

## Contract

- Attribution uses the game's own death-event context — the same hook family as the PvP
  kill hook (`D3ModPvpOnKill`, `patches/X/Server/PVP.cpp.patch`) and the stats hook
  (`patches/X/Server/SGameStats.cpp.patch`).
- Run counters live in run state (the `stats.cpp` pattern), not in save bytes.
- Gold rewards are granted at the credit point (the `AddGold` call pattern); item drops are
  granted at the kill spot through the economy module; XP is left to the progression hooks.
- Monster-vs-monster credit (defenders killing creeps) follows the existing team semantics
  (`cheats.cpp` teams 15/16).

## Boundary

- Not a loot system: quality and drops remain with the game's loot generation and the
  existing filter priority (`docs/mods/LOOT-FILTER.md`); credit only *annotates* the kill.
- No credit across game types: counters and grants activate only in siege runs.
- Counter state is run-local: cleared at restart, never persisted beyond the sidecar.

## Invariants

- One credited kill credits exactly one seat, or no seat (a defender kill) — never two.
- Given the same run seed, counters are identical host-to-client.
- A kill reward (gold grant, boss item) fires at most once per credited kill.

## Borrowed

- Counter-gated events: 2,000 unit kills and 80 wave-unit kills gate the two arenas
  (`STRING 950`).
- Structure kills feeding progression: `BuildingKillsGiveExp=1` (`[Misc]`) — evidence the
  map credits tower kills; whether the port credits defenders the same way is a design
  choice, not a ported fact.
- Boss kills drop named items at the corpse (`Boss_Dies` creates an item at the dying
  unit).
- **Kill gold is never redistributed by script** (confirmed: no gold-grant calls anywhere
  in `war3map.j`) — the map leans on WC3 per-unit bounties, so the last hitter keeps it.
  Our party-shared grant is a deliberate substitution, recorded in the Contract.
- **Wave rewards go to every living, in-play hero** regardless of who killed what: each
  wave hands all eight seats a temporary speed-bonus item (confirmed).
- **Unconfirmed:** whether frenzy and event kills count toward the 2,000/80 gates — the
  counters increment only inside the `*_Dies` bodies that own them. Probe: those bodies
  in the extracted `war3map.j`.

## Acceptance probes

- four heroes kill a wave → per-seat counters sum to the wave size, each kill credited once.
- a defender kill credits no seat but still advances the run counters (after the probe
  above confirms the map rule; otherwise this probe flips).
- kill a wave outside a siege run (switch off) → no counter, no gold delta anywhere.
