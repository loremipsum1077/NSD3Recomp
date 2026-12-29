---
id: nsd3recomp-compat
type: module-design
status: draft
title: 'Compat bridge: making the decomp compile on a host compiler'
parent: nsd3recomp-architecture
tags: [compat, build]
---

# Compat bridge

## Responsibility

Let the decomp's sources compile with a host compiler without a single edit to them. Three things
live here for that: a **prefix header** (`d3_host_prefix.h`) read before every decomp file,
**stand-in headers** placed earlier on the include path than the decomp's own, and **headers for
standard names the Switch toolchain provided and the host does not** (including `src/compat/win32/`
for the POSIX names MinGW lacks, and `NintendoSDK/` for the few SDK shapes the decomp includes).

The prefix header's main job is a type one problem: on the Switch `int64_t` is `long`, on macOS and
MinGW it is `long long`, and the game's source treats `uint64` and `unsigned long` as one type. The
prefix makes them one type on the host too. Platform-layer code that shares a C++ interface with the
game must be compiled with the same prefix, which is why `src/host` and `src/nn` are built with it.

## Boundary

- **Headers only.** This directory implements nothing. The moment a file here does behaviour it has
  moved into the wrong module: behaviour belongs in a platform layer (`src/nn`, `src/gfx`, `src/audio`)
  or in the gap fillers (`nsd3recomp-gapfill`). `src/replace/README.md` and `src/compat/README.md`
  state this rule; it is the reason the two directories stay small.
- **First on the include path**, so a stand-in header wins over the decomp's Switch-specific one.
- **The decomp's top-level `include/` is deliberately not on the path** at all: its `stdio.h`,
  `errno.h` and `setjmp.h` rebind libc names to Switch symbols.

## Decisions

- Fix order for anything in the decomp that cannot compile as it is: provide what it expects here →
  else leave the file out and replace it (`nsd3recomp-gapfill`) → else change the decomp itself,
  guarded, in that repository. Recorded in `docs/ARCHITECTURE.md` ("Approach").
- Per-library compiler settings that change behaviour (whether `char` is unsigned, language level,
  feature macros) are copied from the decomp's own build in `cmake/DecompSources.cmake`, not
  reinvented here; settings that exist only to reproduce the original bytes are dropped.
