# Replay check

Compare a function or bounded call sequence, without a game boot, graphics, network or saves.
The host side compiles the current C++ definitions and their tables from a trusted
NSDiablo3Decomp checkout. The reference side runs the original Switch 2.7.7
AArch64 instructions from **your own** main.elf using Unicorn's dynamic
recompiler. NSD3Recomp builds from source; running that executable twice would
not give an independent oracle. This is a function-level check, not an assertion
of full gameplay parity or a byte-matching compiler test.

## Run locally

From the NSD3Recomp root, with Python 3.10+, a C++17 compiler (set CXX to a
compiler executable if needed), and NSDiablo3Decomp alongside this checkout:

```sh
export D3_DECOMP_DIR=../NSDiablo3Decomp
work=$(mktemp -d)
python3 -m venv "$work/venv"
"$work/venv/bin/python" -m pip install unicorn==2.1.3 pyelftools==0.33
"$work/venv/bin/python" -B tools/replay/check.py \
  --decomp "$D3_DECOMP_DIR" --elf "$D3_DECOMP_DIR/data/2.7.7/main.elf" \
  --case all --seed 42 --out "$work/comparison"
```

Use a **new directory outside Git** for each run. Keep all traces and local
game files private. No ROM filesystem is needed. The ELF digest must match
the public 2.7.7 fingerprint in the Decomp README; the ABI offsets are not
portable to other versions. On Apple silicon Unicorn needs the OS cache-size
query to work. If a sandbox blocks it, use a regular local terminal.

`--case` accepts `rng`, `difficulty`, `loot`, `sno`, `ancient`, `legendary`, `affix`, `drop` or `all` (default). The
unsigned 32-bit seed accepts decimal or hex and resets **before each case**.
`inputs.txt` includes the seed and fixture registrations. `decomp.txt` and
`switch.txt` each contain one line per call: request, arrow, observed result,
post-call RNG seed and carry. Setup commands don't emit records. The CLI
reports the first differing one-based line and both records, including early
EOF. Exit 0 means equal (or completed source-only run), 1 means a difference,
2 means invalid arguments, setup failure or an execution error. A compiler
failure or unsupported ELF is never counted as a pass.

## Coverage and limits

| Case | Records | What is exercised |
| --- | ---: | --- |
| rng | 64 | RandSetSeed_Internal and sequential RandGetDWord calls on the same RNG. |
| difficulty | 4,200 | PlayerCanPlayHandicap for all 20 tiers, five hero levels, 21 rift values and both privacy modes. Includes private level 70 eligibility through Torment XVI and public rift boundaries (#167). Not menu navigation or the separate in-game one-step rule. |
| affix | 331 | LootChooseAffixFromList: 11 boundary and upgrade scenarios, then 64 rounds of five weighted lists. Checks selected ID, original type, ordered definition visits and RNG state. |
| loot | 515 | LootGetCatchupLootTreasureClass: low level, exhausted index, active cooldown, then 32 passes through 16 slots at the eligibility boundary. Checks guaranteed and random rolls, including whether a draw was consumed. Not the complete loot generator. |
| sno | 12 | SNOFileLookupGUID on synthetic Actor and Particle maps. Distinguishes G_GoldPickup from G_Gold_Pickup (#144), wrong groups, case changes and misses. A separate source-only test checks the actual desktop registration generator with both names present. |
| ancient | 213 | LootRollForAncientLegendary: 21 eligibility and reward scenarios, then 64 rounds of three seeded Ancient/Primal roll scenarios. Checks item rank, account binding, reward flag and RNG state. |
| legendary | 278 | sPickLegendary: 22 boundary scenarios and 64 rounds of four weighted catalogs. Both implementations run the preliminary filter, class weighting, compact candidate list, weighted draw and seasonal receipt. |
| drop | 520 | LootDropCatchupLoot: eight progression and boundary calls, then 32 passes over 16 boost slots. Compares selection, level, class targeting and the spawn request through the subsequent timer and index writes. |

For loot the harness provides one actor, level/index/cooldown attributes, a clock
and a pointer to the seeded RNG. GlobalSNOGet returns the selected **slot**;
there is no real treasure database, item creation or save. For SNO the harness
supplies short ASCII names and made-up IDs, not a CoreTOC. Both implementations
compute their own particle lookup hashes. The C++ side uses standard containers
and string adapters; the ELF side uses a one-bucket collision chain, a fixture
group name and limited libc callbacks. Neither side is testing an archive
reader. See `fixture.hpp` and `oracle.py` for the precise dependency boundaries.

### Reading an ancient trace

`--case ancient` starts **after an item has been selected**. Each row resets the
item and player attributes, but RNG advances between rows. After the arrow:
**rank (0 ordinary, 1 Ancient, 2 Primal), account-bound, first Primal received,
RNG seed, carry**. For example, `solo-first` checks that the initial guaranteed
reward is both bound and recorded, while `solo-again` supplies the received
flag up front. This tests the game function, not save persistence.

After the scenario label, inputs in order are item type (0 mundane, 1 eligible,
2 guaranteed Ancient, 3 unequippable), item level, crafter flag, hero level,
force crafter odds, difficulty, difficulty override, zero-based rift tier,
seasonal flag, player count, failure flag, reward already received, best solo
level, looter ID, disable Ancient and disable Primal. The fixture supplies
item-property queries, player attributes, game mode and definition locks.
Its four artificial rift rows, unlock threshold of 3 and odds of 0, 1/2 or 1
are **not live drop rates**. Both sides run the complete rank function,
including the eligibility checks, difficulty override, rift index clamp,
random draws and seasonal first-reward branch. This is a separate test from
`loot`; it does not yet link a treasure class to an item or roll affixes.

### Reading a legendary trace

`--case legendary` starts with a small, synthetic catalog. Read the numbers after
the arrow as **chosen item ID** (−1 if none), **seasonal receipt flag**, zero or
more **(original catalog index, positive weight)** pairs in selection order,
then **RNG seed and carry**. Comparing the intermediate list catches weighting
errors even when the final item happens to be identical. Empty and singleton
pools require no draw. Multi-item cases cover both power-of-two and other
weight totals, excluded entries between eligible ones and class overrides.

Inputs after the label are lootee level, class, ignore-class flag, season, player
present, difficulty, vendor, require equippable, label, forced level, skip Torment
check, disallow Torment drops, then count. Each item has ID, flags, level, minimum
act, required season, base weight, class-0 and class-6 multipliers.

The C++ driver and guest run `sPickItem_PreliminaryFilterOut`,
`sGetLegendaryItemDropWeightIfValidToDrop`, `sPickLegendary` and its inlined
selection logic. The catalog, definition locks, label and item predicates, act,
expansion and rift state are fixtures. The separate seasonal unlock predicate
allows all items and the blacklist is empty. This tests whether the picker
records a matching seasonal drop, **not** whether real content is unlocked.
It does not connect the catch-up roll to a real catalog, generate stats or
call the Ancient roll. See `legendary.hpp` and `legendary.py` for these limits.

### Catch-up drop sequence

Run with `--case drop`. Both sides call the single-player `LootDropCatchupLoot`
body, not a script that merely joins separate rolls. The nested catch-up
selector, `ItemGetValidTargetedClass` and `ItemGetRandomEligibleClass` execute
on both sides. A synthetic victim supplies the input level. The game caps it
to the player level. The real roll selects a treasure slot; **the contents
of that slot are not generated**. We intercept `LootGetLootSpecifiers` with
failure, empty success, or up to four synthetic items. Their rules exercise
the desired class, a follower, a three-class fallback and no eligible class.
Pre-spawn modification and world creation are intercepted, not executed.
This tests routing and progression, not actual treasure tables, live drops
or balance.

Inputs: hero level, boost index (-1 keeps the previous hero state), deadline,
current tick, victim level, class, specifier count (-1 fails), event number.
After the arrow: slot and capped level (-1 if not reached), pre-spawn and
spawn request counts, event (-1 if not sent), updated boost index and unsigned
deadline, callback order (1 modify, 2 spawn, 3 deadline, 4 index), four
player/follower class pairs (unused positions are zero), RNG seed and carry.
The opening sequence checks failed generation, immediate retry, one tick
before and at cooldown expiry, and 32-bit timer rollover. Successful generation
with an empty list still requests spawning and advances the boost counter.

## Source-only checks and CI

```sh
export D3_DECOMP_DIR=../NSDiablo3Decomp
work=$(mktemp -d)
python3 -B tools/replay/check.py --candidate-only --decomp "$D3_DECOMP_DIR" --out "$work/source"
python3 -B -m unittest discover -s tools/replay -v
```

The GitHub Actions job pins the public Decomp source revision, compiles and
exercises the eight C++ fixtures and tests the comparator and failure modes.
It requires neither Unicorn nor player data, uploads nothing and **does not**
establish console parity. Run the local comparison against the Decomp revision
under review. Record the two source revisions, seed, case, counts and exit code
when reporting a regression; don't post the generated files.

### Reading an affix trace

Run with `--case affix`. The request gives the label, caller-supplied total
weight, incoming type, quality, Ancient rank, player class, hireling class,
candidate count and definition count. Each definition is a six-number row:
base weight, multipliers for player classes 0 and 6 and hireling 1, type and
upgrade ID. IDs start at 1; only the first candidate-count rows are selectable.
The rest can be upgrade targets. After the arrow: **returned ID, outgoing
type, each definition ID locked in order, then RNG seed and carry**.

The two sides run the picker, class/hireling weighting and upgrade logic.
Only the list storage, balance lookups and pointer to the seeded RNG are
fixtures. Nonpositive totals consume no draw. The deliberately inconsistent
`exhausted` total tests fall-through without a type write. In `primal` the
upgrade chain changes the ID but not the original type. This is not list
construction, actual drop odds, affix value generation or a full item drop.

## Add a case

1. In `tools/replay/check.py`, extend `CASES` and `commands`. Use bounded,
   deterministic requests with explicit input units. Use a shared seed, not
   precomputed outputs. Specify the observable state before implementing either side.
2. In `source.py`, select the real definitions and tables by declaration. The
   extractor expects a single definition and a closing brace at column zero;
   fail on source drift instead of substituting a hand-written algorithm.
   Include required headers or boundary adapters in `fixture.hpp`, and parse
   and validate the request in `driver.hpp`. Never commit generated C++.
3. Look up the original symbol in Decomp's functions.csv. Add an `Oracle.run`
   branch in `oracle.py` that sets up matching arguments, memory layout and
   signedness. Let the guest execute the function and any logic under test.
   Hook only external services, document each boundary and bound execution.
4. Add source-only tests covering success, rejection and side effects. Run the
   local comparison both alone and in `all`. As a negative control, change one
   result in a throwaway source copy and check that exit 1 names the right line.
   Update the counts and limitations here.
