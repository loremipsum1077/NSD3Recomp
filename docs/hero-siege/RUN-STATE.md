---
id: hero-siege-run-state
type: module-design
status: draft
title: "Run lifecycle: events, death, defeat and restart"
parent: hero-siege-architecture
references: [hero-siege-waves, hero-siege-heroes]
tags: [hero-siege]
---

## Responsibility

Owns the run lifecycle: the start gate (all seats picked before waves begin), special-event
windows (clock- and kill-count-gated encounters, with the pause windows they carry), death
penalties and timed revive, defeat when the castle falls or all heroes are dead, victory at
the final wave, and restart.

## Contract

- Run state and all clocks live server-side (host or headless host); clients learn state
  through existing traffic — no new message types.
- The start gate holds the wave clock until every seat has picked (AI-hero seats auto-pick
  through `ai_heroes.cpp`).
- Event windows are mode-owned encounters using the `worldboss.cpp` spawn pattern; their
  gates read counters from `hero-siege-credit`.
- Death follows the game's multiplayer death menu; the siege penalty (gold fine + timed
  revive at the hub anchor + a pause window) is applied through the same revive-call family
  `ai_heroes.cpp` uses (`CanReviveAtCorpse` etc.), never by closing the death screen
  early — a closed-but-not-revived hero strands the player (known landmine, `cheats.cpp`).
- The end of a run uses the game's own game-end paths (the `rift_close.cpp` conductor-rewrite
  precedent), firing defeat for every seat at once.

## Boundary

- Single-seat siege play rides the four-wide party (optionally with AI seats); no separate
  solo netcode.
- No new save bytes: run state and event flags reset with the sidecar, and a crash must not
  leave a hero unrecoverable in an unmodded build.
- Event rewards are economy/credit grants; run-state owns the windows, not the payouts.

## Invariants

- All players start and end the same run together.
- Every penalty path lands on a working revive: no penalty can strand a hero.
- A run can be restarted from the hub without re-creating the save.

## Borrowed

- Death penalty: "You lost 10000 gold and you will revive after 2 minutes" (`war3map.j`).
- Event pause: revived heroes are "revived and paused. Wait for time out of special
  event." (`war3map.j`).
- Defeat: all seats receive "YOU LOSE PLAY AGAIN" at once (`CustomDefeatBJ` for players
  0–7).
- Castle invulnerability windows during intro and event phases (`war3map.j` castle
  triggers).
- Event list and gates (`STRING 950`): unkillable Muradin at 12:30, survive 2 minutes for
  50,000 gold; the 25-minute gold event; 2,000-kill arena; 80-wave arena; Hero Image and
  all-image fights; Spirit Beast; Frost Infernal.
- Easy mode with 100,000 gold and single-player auto-easy (`STRING 962`) — confirmed in the
  map text; ported as mode settings, not a separate ladder.
- **Final wave flow (confirmed from the script):** after two scripted boss deaths the
  engine destroys every wave trigger, gives the castle an unkillable ability, runs a
  60-second "Final Wave:" countdown, pauses all units, clears hero buffs and resets
  cooldowns, teleports all eight heroes to a final-arena rect, and fades to a cinematic —
  the final battle proper. Re-cut as: the conductor stops the schedule, restores the
  hub, and moves the party to a final-battle scene.
- **Unconfirmed:** the final battle's resolution and victory presentation
  (`Archimonde_Dies`, `Boss1_Exit`, `Amageddon_*` bodies), and what "paused" forbids
  exactly. Probe: those trigger bodies in `war3map.j`.

## Acceptance probes

- breach the hub → every seat sees the defeat in the same frame and can start a new run
  from the hub without leaving the game.
- reach 2,000 credited kills → the gated arena opens exactly once for the run.
- die with ≥10,000 gold → gold drops by the fine, the hero revives at the hub on the
  timer, and is controllable afterwards (death menu closed *and* revived).
- headless host runs a full run to the final wave with three AI seats.
