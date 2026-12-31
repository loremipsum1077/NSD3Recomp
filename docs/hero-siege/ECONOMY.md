---
id: hero-siege-economy
type: module-design
status: draft
title: Gold, shops and the item economy
parent: hero-siege-architecture
depends-on: [hero-siege-lanes]
references: [hero-siege-credit]
tags: [hero-siege]
---

## Responsibility

Owns the in-run economy: gold earned through credited kills, shops at the lane junctions,
the curated item pool and its purchases, boss drops, and the stat-tome cash-out of a
player's whole purse.

## Contract

- Gold is the game's gold, with the game's cap (`kMaxGold`); there is no siege currency.
  Every grant comes from a credited event (`hero-siege-credit`).
- Shops are operable gizmos on the game's vendor path (the Griffyth vendor / `NPCOperate`
  precedent in `pvp.cpp`); stock comes from a shop-list file beside the save naming item
  SNOs from the player's copy.
- The item pool is re-cut from the copy's items; quest-style items are existing items with
  re-curated affixes, never new item types.
- Stat tomes apply as persistent attribute overrides (the `zone_levels` injection
  mechanism) recorded in the sidecar, so an unmodded save is untouched.
- Drops ride the ordinary loot path: generation, the loot filter priority order and
  auto-salvage stay in charge (`nsd3recomp-mods`).

## Boundary

- Not a loot system: no new drop engine, no parallel drop tables beyond re-curated lists.
- Shops cannot sell an item the player's copy does not contain.
- Prices and gold amounts are this mode's numbers; WC3 prices are reference only.
- No gold enters or leaves the shared stash as a result of a run (see Borrowed — unconfirmed).

## Invariants

- Shop stock and prices are identical for every seat in a run.
- Every gold delta is traceable to a credited event; there is no ambient gold.
- The tome cash-out consumes the player's entire purse in one action and is disabled
  during the 25-minute event window.

## Borrowed

- Item pool: the map's 57 custom item records ("Ring of Superiority", "Lightning Sword",
  "Shield of Invincibility", "Key of Three Moons", "Ankh of Reincarnation", "Tome of
  Knowledge +100", orbs and potions) as *categories* to re-cut, not as shipped items.
- Bosses drop named items at the kill spot (`Boss_Dies` creates items at the dying unit).
- Tome rule: `-buy tomes` spends all gold on all-property tomes, needs ≥50,000 gold, not
  active during special event 2 (`STRING 953`).
- Economy constants as shape only: `TradingIncLarge=5000`/`TradingIncSmall=500`, Easy-mode
  starting gold 100,000 (125,000 for random picks) (`[Misc]`, `STRING 962`).
- **Unconfirmed:** stock, prices, per-kill gold amounts, and whether run gold is wiped at
  the end. Probe: `Trig_Shop_*` bodies and the gold-grant calls in the custom-unit/item
  records of the extracted copy.

## Acceptance probes

- two seats at the same shop → identical stock and prices.
- buy a stat tome → the hero's attributes change immediately and on next launch; delete
  the sidecar line → the bonus is gone and an unmodded build still loads the save.
- a full purse before the tome purchase ends at zero gold; no gold change outside credited
  events.
