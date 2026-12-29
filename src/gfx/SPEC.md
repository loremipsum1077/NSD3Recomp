---
id: nsd3recomp-gfx
type: module-design
status: draft
title: 'Graphics: NVN on Metal, Vulkan and nothing'
parent: nsd3recomp-architecture
depends-on: [nsd3recomp-host]
references: [nsd3recomp-shaders]
tags: [graphics, nvn, metal, vulkan]
---

# Graphics

## Responsibility

Be the Switch's graphics driver. The game draws through its own `Gfx/Gfx*.h` interface with one
backend written against NVN (`src/X/Client/Gfx/NX64/`), and this module answers the 114 NVN entry
points that backend actually uses, out of NVN's 498. Keeping the game's backend in the build is the
decided approach; see `docs/ARCHITECTURE.md` ("Graphics") for why it beat writing a host backend.

## Backends and how one is chosen

| Directory | Host | Chosen when |
|---|---|---|
| `metal/` | macOS, iOS | Apple and `D3_MAC_VULKAN=OFF` |
| `vulkan/` | Windows, Linux, Steam Deck, Android | Vulkan headers are found; on a Mac with `D3_MAC_VULKAN=ON` through MoltenVK |
| `headless/` | any | no Vulkan headers, `D3_HEADLESS_HOST`, or the dedicated probe |
| `null/` | any | always linked; supplies the default entry points the chosen backend leaves undefined, and is what `D3_HEADLESS=1` runs on |

`null/`'s entry points are generated (`tools/gen_nvn_null.py`) from the decomp's NVN headers plus the
bootstrap's `nvn_entry_points.inc`, so the fallback follows the decomp instead of a hand-kept list.

## Boundary

- **The game owns the memory.** Every pool's memory belongs to the game; backends wrap those pages
  directly instead of allocating their own. That zero-copy rule is what makes static meshes draw
  without copying — and it is what forces the two exceptions: constant blocks are copied per draw, and
  draws of up to 6,000 indices copy their vertices and indices when recorded because the game rewrites
  per-frame geometry later in the same frame. Each frame also waits for the GPU before the game
  continues, since the next frame writes into the same memory.
- **Post-processing and upscaling live outside the game's draw path.** `vulkan/post/` and
  `vulkan/fsr3/` run on the finished picture, `vulkan/touch/` draws touch controls; none of them may
  change what the game itself submits. Host-only picture options belong to a mod (`nsd3recomp-mods`),
  not to a backend.
- **Shader bytes come from the translator, not from here.** This module receives translated host
  shader code from the cache the shader tools produce (`nsd3recomp-shaders`); it never decodes Switch
  GPU machine code itself.
- **No C++ across the boundary.** The game's types, SDL's types and this module's types stay apart;
  the program links its own static C++ library for exactly this reason (`docs/ARCHITECTURE.md`, "The
  private C++ library").

## Invariants

- A backend implements only what it can; everything else stays a `null/` default rather than a
  half-working guess. A new area that draws wrong is usually a missing entry point, not a wrong one.
- Adding a feature to one backend does not license a rewrite of the other; Metal and Vulkan are
  independent implementations of the same entry-point contract, and behaviour that only exists on one
  is a host difference, not a game feature.
