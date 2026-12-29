---
id: nsd3recomp-gapfill
type: module-design
status: draft
title: 'Gap fillers: replace, libc and data pulled from the copy'
parent: nsd3recomp-architecture
depends-on: [nsd3recomp-compat]
tags: [replace, libc, data]
---

# Gap fillers

## Responsibility

Supply definitions the build needs and the decomp does not provide. Three shapes, each with a
different expiry date:

- **`src/replace/`** — code the game needs that the decomp has not recovered yet (protobuf 2.6.0's
  small public-behaviour classes, an offline curl), plus `unimplemented.c`, which stops the program
  and prints the name of any function nothing defines. Nothing here replaces the Switch, and each file
  is meant to disappear: when the decomp grows the real thing, the link reports the symbol twice and
  that is the cue to delete the stand-in.
- **`src/libc/`** — pieces of the Switch's C library the source depends on by **layout or name**
  (nnmusl mutexes, `nmusl`-flavoured names, the host heap doors for Windows and Android, the POSIX
  shims MinGW needs). These do not expire: they exist as long as the game is compiled against Switch
  libc shapes.
- **Generated data** (`d3_extracted`, from `tools/extract_data.py`, and `d3_vorbis_setups`) — 286
  variables that exist in the original program but are declared-only in the decomp, because the decomp
  tracks functions. Each becomes a block of bytes in which every pointer is a string literal or a
  reference to another symbol, rebuilt from the player's dump. A stopgap until the decomp defines them
  as real source.

## Boundary

- **Depends on the compat bridge, not on the game's internals.** Gap fillers are linked as objects
  beside the decomp's objects (`d3_replace`, `d3_extracted`, `d3_vorbis_setups`) and compiled with the
  decomp's flags; they never include game-private headers to reach around a boundary.
- **Never a place for platform behaviour.** If a gap is really a missing console service, it belongs
  in `src/nn`; if it is a missing host capability, in the host layer. A file here is only ever a
  definition the decomp lacks.
- **Data extracted from the copy stays out of git** and is regenerated per build; a checkout of this
  repository compiles with no game content in it.

## Invariant

A stand-in here must be *removable*. When a replacement stops being removable, it is not a gap filler
— it is a divergence from the decomp, and the fix belongs in the decomp's own repository.
