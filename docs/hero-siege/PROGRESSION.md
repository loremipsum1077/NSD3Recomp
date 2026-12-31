---
id: hero-siege-progression
type: module-design
status: draft
title: Hero progression and the difficulty ladder
parent: hero-siege-architecture
references: [hero-siege-credit, hero-siege-waves]
tags: [hero-siege]
---

## Responsibility

Owns how heroes grow inside a run (XP and gold from kills, level cap, skill-kit curation)
and how the run itself ramps (difficulty ladder, monster level curve).

## Contract

- XP flow rides the existing hooks: the `Experience.cpp.patch` multiplier
  (`D3ModExperience`) and the zone XP-level rules (`D3ModZoneXpLevel`); the cap is a mod
  setting enforced at grant, default 30 (the map's `MaxHeroLevel`).
- The monster curve is a Hero Siege schedule file beside the save, sibling to
  `zone_levels.txt`, injected at monster creation the way `D3ModZoneLevel` injects fixed
  levels, with the existing upscaling path for higher run levels.
- A hero's siege kit is a curated selection of the class's existing powers shown in the
  game's Skills menu — the SkillKit lookup family (dual-class precedent), not new powers.
- Difficulty choice is a `mod_rows.h` setting fixed at run start.

## Boundary

- No new XP or level system; no XP source outside credited kills and the game's own grants.
- Difficulty overrides apply only in siege game types; campaign, rifts and existing zone
  levels are untouched.
- Passive and skill choices stay on the game's own trait/skill paths (`CMSG_TRY_ASSIGN_TRAITS`).

## Invariants

- Wave difficulty and hero level advance on the same run clock (`hero-siege-waves`).
- Two runs at the same ladder setting produce the same monster stat curve.
- The cap changes siege grants only: a capped siege hero keeps gaining XP normally in any
  non-siege game.

## Borrowed

- `MaxHeroLevel=30` (`[Misc]`).
- The ladder: extreme mode level 1–999, level 4 selected at game start, changeable once,
  active only at "game level 1" (`STRING 953`, `STRING 962`); re-cut as the run difficulty
  setting.
- "Game level" is confirmed as a scripted escalation, not a day-of-week notion: the
  engine runs a "Power Up:" ladder — "Level 2 Time:" at 600 s, "Level 3 Time:" at 500 s,
  then 400 s, then 300 s cycles — raising a per-lane difficulty multiplier from 1 to 4,
  which scales boss stats and speeds the lane-stream and boss-cycle timers. Ported as
  the run's clock-driven difficulty ramp, owned by waves and run-state.
- Extreme level is confirmed as a chat-set integer (`-extreme NN`, two digits, mapped to
  1–99 in this copy; `STRING 953` describes 1–999), changeable once per run, and it feeds
  the boss stat formula (× (25 + 25 × level)). This matches the strings' claim that it is
  only settable while "game level 1" holds — the level ladder is what closes the window.
- Ability tier schedule (ultimate at hero level 10, bonus skill at 20, four tiers of four
  levels) comes from 2.22-era guide text — **unconfirmed for 3.34**; probe: hero unit
  records in the custom-unit blob and the `[A000]` ability records for level fields.

## Acceptance probes

- ladder 4 vs ladder 40 → monster stat curves differ per schedule at the same hero level.
- a siege hero at the cap stops gaining XP inside the run but gains normally in a campaign
  run in the same build.
- a curated kit shows in the Skills menu and costs against the hero's own resource pool
  exactly as the classless/dual-class scaling does.
