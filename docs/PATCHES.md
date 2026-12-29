---
id: nsd3recomp-patches
type: module-design
status: draft
title: 'Patching the game: every change to the decomp is a build-time patch'
parent: nsd3recomp-architecture
references: [nsd3recomp-mods, nsd3recomp-build]
tags: [patches, mods]
---

# Patching the game

The decomp stays identical to the original game. Every change we make to its source is a
patch, applied to a copy of the file at build time and compiled in place of the original.
The decomp itself is only changed to make it match the original better, or to fix a mistake
in the decomp (code that doesn't do what the original does).

## Where patches live

- **`patches/<decomp path>.patch`**: one file per decomp source file.
  `patches/X/Client/CHero.cpp.patch` changes the decomp's `src/X/Client/CHero.cpp`.
- **`cmake/DecompSources.cmake`**: patches whose text is built from a setting or a loop
  (a value baked in at build time, one patch per button, and so on). These have a
  `# Kind: …` comment. A decomp file's patches are all in one place or the other, never split,
  because the order they apply in matters.

## Kinds

Every patch says which kind it is:

| Kind | What it is |
|---|---|
| `fix` | Fixes a bug in the original game (issue 235's follower pane, say). Always on. |
| `mod` | A change players choose: a setting in the Mods menu, a cheat, a new feature. |
| `port` | What running on PC, Mac, Linux and phones needs: platform, data, online, speed, crash logs. |

Bug fixes are rare and each one should say why it is a bug in the original, not ours.

## The format

```
# Comments right above a patch explain it: what it changes and why.
@@ patch mod
@@ when D3_NO_SWITCH
@@ find
    if (tPlayer.eJoinTeam != TEAM_INVALID)
@@ replace
    if (tPlayer.eJoinTeam != TEAM_INVALID && !GameTypeIsPvP())
@@ end

@@ append port
#include "@PROJECT_SOURCE_DIR@/src/mods/followers_spawn.inc"
@@ end
```

- `@@ patch KIND` replaces the `find` text with the `replace` text. The `find` text must appear
  **exactly once** in the file, or the build stops with an error naming it. Everything between the
  markers is literal C++, newlines and blank lines included.
- `@@ append KIND` adds lines after the end of the file, so the original's line numbers stay.
- `@@ when CONDITION` (optional) is a CMake condition (`D3_NO_SWITCH`, `D3_HEADLESS_HOST`,
  `NOT D3_DEDICATED_PROBE`, …). The patch is left out when it is false.
- `@PROJECT_SOURCE_DIR@` stands for the NSD3Recomp checkout.
- A file's patches apply in order, so a later one may find text an earlier one wrote.
- Keep a change on the original's lines where you can, so "Game check failed: line N"
  numbers in crash logs stay the original's.

## Making a patch

1. Copy the patched file from a build (`<build>/generated/mods/<decomp path>`), or the
   decomp's original if it has no patches yet, and edit the copy.
2. Run

       python3 tools/patch_files.py new <decomp checkout> <decomp path> <edited copy> --kind mod

   It compares your copy with the original (plus the file's existing patches) and adds each
   change to `patches/<decomp path>.patch`, with enough lines around it to be unique.
3. Replace its `# TODO` comment with what the change does and why.

`python3 tools/patch_files.py list patches` counts the patches by kind.

## Checking

`tools/patch_check/check_all.sh <decomp checkout>` applies every patch, for every build profile
(Switch, PS4, headless host, probe) on every platform, in about a minute, with no game data or
compiler. GitHub runs it on every pull request here and in the decomp. If a decomp change breaks a
patch, change the patch here first so it works with both the old and the new text, then merge the
decomp change.
